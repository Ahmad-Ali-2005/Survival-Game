// Copyright 1998-2015 Epic Games, Inc. All Rights Reserved.

#include "World/SGameMode.h"
#include "Player/SPlayerController.h"
#include "Player/SPlayerState.h"
#include "World/SGameState.h"
#include "Player/SCharacter.h"
#include "UI/SHUD.h"
#include "SurvivalGame/STypes.h"
#include "Player/SSpectatorPawn.h"
#include "AI/SZombieAIController.h"
#include "AI/SZombieCharacter.h"
#include "World/SPlayerStart.h"
#include "Mutators/SMutator.h"
#include "Items/SWeapon.h"
#include "TimerManager.h"
#include "Engine/Engine.h"
#include "Kismet/GameplayStatics.h"
#include "EngineUtils.h"
#include "Components/CapsuleComponent.h"
#include "Engine/LevelScriptActor.h"
#include "SurvivalGame/SurvivalGame.h"

#include "Kismet/KismetMathLibrary.h" // For random integer generation
#include "Structures/SpatialHash.h"

// For adding mesh programmatically
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"

ASGameMode::ASGameMode()
{
	/* Assign the class types used by this gamemode */
	PlayerControllerClass = ASPlayerController::StaticClass();
	PlayerStateClass = ASPlayerState::StaticClass();
	GameStateClass = ASGameState::StaticClass();
	SpectatorClass = ASSpectatorPawn::StaticClass();

	BotPawnClass = ASZombieCharacter::StaticClass();

	bAllowFriendlyFireDamage = false;
	bSpawnZombiesAtNight = true;

	/* Start the game at 16:00 */
	TimeOfDayStart = 16 * 60;
	BotSpawnInterval = 5.0f;

	/* Default team is 1 for players and 0 for enemies */
	PlayerTeamNum = 1;

	// You may want to make this number dynamic as players survived multiple nights
	MaxPawnsInZone = 20;

	// Create spatial hash for zombies
	GridHash = new SpatialHash(500.f);
}

ASGameMode::~ASGameMode()
{
	if (GridHash)
	{
		delete GridHash;
		GridHash = nullptr;
	}
}


void ASGameMode::RegisterZombie(ASZombieCharacter* Zombie)
{
	if (!Zombie || !GridHash) return;
	GridHash->Insert(Zombie);
}

void ASGameMode::UnregisterZombie(ASZombieCharacter* Zombie)
{
	if (!Zombie || !GridHash) return;
	GridHash->Remove(Zombie);
}

void ASGameMode::UpdateZombiePosition(ASZombieCharacter* Zombie)
{
	if (!Zombie || !GridHash) return;
	GridHash->Update(Zombie);
}

void ASGameMode::GetNearbyZombies(const FVector& Position, float Radius, TArray<ASZombieCharacter*>& OutZombies) const
{
	OutZombies.Reset();
	if (!GridHash) return;
	TArray<AActor*> Found;
	GridHash->QueryRadius(Position, Radius, Found);
	for (AActor* A : Found)
	{
		ASZombieCharacter* Z = Cast<ASZombieCharacter>(A);
		if (Z)
		{
			OutZombies.AddUnique(Z);
		}
	}
}

void ASGameMode::InitGameState()
{
	Super::InitGameState();

	ASGameState *MyGameState = Cast<ASGameState>(GameState);
	if (MyGameState)
	{
		MyGameState->ElapsedGameMinutes = TimeOfDayStart;
	}
}

void ASGameMode::PreInitializeComponents()
{
	Super::PreInitializeComponents();

	/* Set timer to run every second */
	GetWorldTimerManager().SetTimer(TimerHandle_DefaultTimer, this, &ASGameMode::DefaultTimer, GetWorldSettings()->GetEffectiveTimeDilation(), true);
}


void ASGameMode::StartMatch()
{
	if (!HasMatchStarted())
	{
		Super::StartMatch();

		// Begin level 1
		StartLevel(1);
	}
}



void ASGameMode::DefaultTimer()
{
	// Maintain existing game state updates (if any)
	if (IsMatchInProgress())
	{
		ASGameState* MyGameState = Cast<ASGameState>(GameState);
		if (MyGameState)
		{
			// Remove dynamic time update logic
			//MyGameState->SetNightState(); // Optional: Update night state if needed for other mechanics
		}
	}
}

void ASGameMode::StartLevel(int LevelNumber)
{
	if (!TimeOfDayManager)
	{
		TimeOfDayManager = GetWorld()->SpawnActor<ASTimeOfDayManager>();
	}

	// Set static time in the game state
	ASGameState* MyGameState = Cast<ASGameState>(GameState);
	if (MyGameState)
	{
		MyGameState->SetLevelTime(LevelNumber);
	}

	// Start the wave for this level
	SpawnZombieWave(LevelNumber);
}


FVector GenerateRandomSpawnLocation()
{
	FVector Origin(0.0f, 0.0f, 200.0f); // Adjust base location
	FVector Range(1000.0f, 1000.0f, 0.0f); // Adjust range
	return Origin + FMath::RandPointInBox(FBox(-Range, Range));
}

void ASGameMode::SpawnZombieWave(int LevelNumber)
{
	int NumZombies = LevelNumber * 2; // 2 zombies per level
	ZombiesRemaining = NumZombies;

	for (int i = 0; i < NumZombies; ++i)
	{
		// Call SpawnNewBot to handle the spawning logic
		SpawnNewBot();
	}

	UE_LOG(LogTemp, Log, TEXT("Spawned %d zombies for Level %d"), NumZombies, LevelNumber);
}



bool ASGameMode::CanDealDamage(class ASPlayerState* DamageCauser, class ASPlayerState* DamagedPlayer) const
{
	if (bAllowFriendlyFireDamage)
	{
		return true;
	}

	/* Allow damage to self */
	if (DamagedPlayer == DamageCauser)
	{
		return true;
	}

	// Compare Team Numbers
	return DamageCauser && DamagedPlayer && (DamageCauser->GetTeamNumber() != DamagedPlayer->GetTeamNumber());
}


FString ASGameMode::InitNewPlayer(class APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal)
{
	FString Result = Super::InitNewPlayer(NewPlayerController, UniqueId, Options, Portal);

	ASPlayerState* NewPlayerState = Cast<ASPlayerState>(NewPlayerController->PlayerState);
	if (NewPlayerState)
	{
		NewPlayerState->SetTeamNumber(PlayerTeamNum);
	}

	return Result;
}


float ASGameMode::ModifyDamage(float Damage, AActor* DamagedActor, struct FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser) const
{
	float ActualDamage = Damage;

	ASBaseCharacter* DamagedPawn = Cast<ASBaseCharacter>(DamagedActor);
	if (DamagedPawn && EventInstigator)
	{
		ASPlayerState* DamagedPlayerState = Cast<ASPlayerState>(DamagedPawn->GetPlayerState());
		ASPlayerState* InstigatorPlayerState = Cast<ASPlayerState>(EventInstigator->PlayerState);

		// Check for friendly fire
		if (!CanDealDamage(InstigatorPlayerState, DamagedPlayerState))
		{
			ActualDamage = 0.f;
		}
	}

	return ActualDamage;
}


bool ASGameMode::ShouldSpawnAtStartSpot(AController* Player)
{
	/* Always pick a random location */
	return false;
}


AActor* ASGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
	TArray<APlayerStart*> PreferredSpawns;
	TArray<APlayerStart*> FallbackSpawns;

	/* Get all playerstart objects in level */
	TArray<AActor*> PlayerStarts;
	UGameplayStatics::GetAllActorsOfClass(this, APlayerStart::StaticClass(), PlayerStarts);

	/* Split the player starts into two arrays for preferred and fallback spawns */
	for (int32 i = 0; i < PlayerStarts.Num(); i++)
	{
		APlayerStart* TestStart = Cast<APlayerStart>(PlayerStarts[i]);

		if (TestStart && IsSpawnpointAllowed(TestStart, Player))
		{
			if (IsSpawnpointPreferred(TestStart, Player))
			{
				PreferredSpawns.Add(TestStart);
			}
			else
			{
				FallbackSpawns.Add(TestStart);
			}
		}

	}

	/* Pick a random spawnpoint from the filtered spawn points */
	APlayerStart* BestStart = nullptr;
	if (PreferredSpawns.Num() > 0)
	{
		BestStart = PreferredSpawns[FMath::RandHelper(PreferredSpawns.Num())];
	}
	else if (FallbackSpawns.Num() > 0)
	{
		BestStart = FallbackSpawns[FMath::RandHelper(FallbackSpawns.Num())];
	}

	/* If we failed to find any (so BestStart is nullptr) fall back to the base code */
	return BestStart ? BestStart : Super::ChoosePlayerStart_Implementation(Player);
}

bool ASGameMode::IsSpawnpointAllowed(APlayerStart *SpawnPoint, AController *Controller)
{
	if (Controller == nullptr || Controller->PlayerState == nullptr)
		return true;

	/* Check for extended playerstart class */
	ASPlayerStart* MyPlayerStart = Cast<ASPlayerStart>(SpawnPoint);
	if (MyPlayerStart)
	{
		return MyPlayerStart->GetIsPlayerOnly() && !Controller->PlayerState->IsABot();
	}

	/* Cast failed, Anyone can spawn at the base playerstart class */
	return true;
}


bool ASGameMode::IsSpawnpointPreferred(APlayerStart* SpawnPoint, AController* Controller)
{
	if (SpawnPoint)
	{
		/* Iterate all pawns to check for collision overlaps with the spawn point */
		const FVector SpawnLocation = SpawnPoint->GetActorLocation();
		for (TActorIterator<APawn> It(GetWorld()); It; ++It)
		{
			ACharacter *OtherPawn = Cast<ACharacter>(*It);
			if (OtherPawn)
			{
				const float CombinedHeight = (SpawnPoint->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + OtherPawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()) * 2.0f;
				const float CombinedWidth = SpawnPoint->GetCapsuleComponent()->GetScaledCapsuleRadius() + OtherPawn->GetCapsuleComponent()->GetScaledCapsuleRadius();
				const FVector OtherLocation = OtherPawn->GetActorLocation();

				// Check if player overlaps the playerstart
				if (FMath::Abs(SpawnLocation.Z - OtherLocation.Z) < CombinedHeight && (SpawnLocation - OtherLocation).Size2D() < CombinedWidth)
				{
					return false;
				}
			}
		}

		/* Check if spawnpoint is exclusive to players */
		ASPlayerStart *MyPlayerStart = Cast<ASPlayerStart>(SpawnPoint);
		if (MyPlayerStart)
		{
			return MyPlayerStart->GetIsPlayerOnly() && !Controller->PlayerState->IsABot();
		}
	}

	return false;
}

void ASGameMode::SpawnNewBot()
{
	if (!BotPawnClass) // Validate BotPawnClass
	{
		UE_LOG(LogGame, Error, TEXT("BotPawnClass is not set. Cannot spawn bots!"));
		return;
	}

	FTransform SpawnTransform;
	if (!FindBotSpawnTransform(SpawnTransform)) // Validate spawn location
	{
		UE_LOG(LogGame, Warning, TEXT("Failed to find bot spawn transform for SpawnNewBot."));
		return;
	}

	// Spawn the bot
	APawn* SpawnedBot = GetWorld()->SpawnActor<APawn>(BotPawnClass, SpawnTransform);
	if (SpawnedBot)
	{
		ASZombieCharacter* SpawnedZombie = Cast<ASZombieCharacter>(SpawnedBot);
		if (SpawnedZombie)
		{
			//// Generate a random ammo type
			//int32 RandomIndex = FMath::RandRange(0, 2); // Generates 0, 1, or 2
			//EAmmoType RandomAmmoType = static_cast<EAmmoType>(RandomIndex);

			//// Assign the vulnerability
			//SpawnedZombie->SetVulnerableAmmoType(RandomAmmoType);

			//// Log the spawned zombie's ammo vulnerability
			//FString AmmoTypeName;
			//switch (RandomAmmoType)
			//{
			//case EAmmoType::NineMM:   AmmoTypeName = TEXT("NineMM"); break;
			//case EAmmoType::Shotgun:  AmmoTypeName = TEXT("Shotgun"); break;
			//case EAmmoType::Rifle:    AmmoTypeName = TEXT("Rifle"); break;
			//default:                  AmmoTypeName = TEXT("Unknown"); break;
			//}

			//UE_LOG(LogGame, Log, TEXT("Spawned zombie with Ammo Vulnerability: %s"), *AmmoTypeName);
		}
		else
		{
			UE_LOG(LogGame, Warning, TEXT("Spawned bot is not a zombie character."));
		}
	}
	else
	{
		UE_LOG(LogGame, Error, TEXT("Failed to spawn bot."));
	}
}




/* Used by RestartPlayer() to determine the pawn to create and possess when a bot or player spawns */
UClass* ASGameMode::GetDefaultPawnClassForController_Implementation(AController* InController)
{
	if (Cast<ASZombieAIController>(InController))
	{
		return BotPawnClass;
	}

	return Super::GetDefaultPawnClassForController_Implementation(InController);
}


bool ASGameMode::CanSpectate_Implementation(APlayerController* Viewer, APlayerState* ViewTarget)
{
	/* Don't allow spectating of other non-player bots */
	return (ViewTarget && !ViewTarget->IsABot());
}


void ASGameMode::PassifyAllBots()
{
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		ASZombieCharacter* AIPawn = Cast<ASZombieCharacter>(*It);
		if (AIPawn)
		{
			AIPawn->SetBotType(EBotBehaviorType::Passive);
		}
	}
}


void ASGameMode::WakeAllBots()
{
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		ASZombieCharacter* AIPawn = Cast<ASZombieCharacter>(*It);
		if (AIPawn)
		{
			AIPawn->SetBotType(EBotBehaviorType::Patrolling);
		}
	}
}


void ASGameMode::SpawnBotHandler()
{
	UE_LOG(LogTemp, Warning, TEXT("SpawnBotHandler called"));

	if (!bSpawnZombiesAtNight)
	{
		return;
	}

	ASGameState* MyGameState = Cast<ASGameState>(GameState);
	if (MyGameState)
	{
		/* Only spawn bots during night time */
		if (MyGameState->GetIsNight())
		{
			int32 PawnsInWorld = 0;
			for (TActorIterator<APawn> It(GetWorld()); It; ++It)
			{
				++PawnsInWorld;
			}

			/* Check number of available pawns (players included) */
			if (PawnsInWorld < MaxPawnsInZone)
			{
				SpawnNewBot();
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("Max pawns in zone reached: %d"), PawnsInWorld);
			}
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("It's not night. Zombies won't spawn."));
		}
	}
}



void ASGameMode::OnNightEnded()
{
	// Do nothing (can be used to apply score or trigger other time of day events)
}

void ASGameMode::Killed(AController* Killer, AController* VictimPlayer, APawn* VictimPawn, const UDamageType* DamageType)
{
	// Do nothing (can we used to apply score or keep track of kill count)
}


void ASGameMode::SetPlayerDefaults(APawn* PlayerPawn)
{
	Super::SetPlayerDefaults(PlayerPawn);

	SpawnDefaultInventory(PlayerPawn);
}


void ASGameMode::SpawnDefaultInventory(APawn* PlayerPawn)
{
	ASCharacter* MyPawn = Cast<ASCharacter>(PlayerPawn);
	if (MyPawn)
	{
		for (int32 i = 0; i < DefaultInventoryClasses.Num(); i++)
		{
			if (DefaultInventoryClasses[i])
			{
				FActorSpawnParameters SpawnInfo;
				SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				ASWeapon* NewWeapon = GetWorld()->SpawnActor<ASWeapon>(DefaultInventoryClasses[i], SpawnInfo);

				MyPawn->AddWeapon(NewWeapon);
			}
		}
	}
}


/************************************************************************/
/* Modding & Mutators                                                   */
/************************************************************************/


void ASGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	/* Spawn all mutators. */
	for (int32 i = 0; i < MutatorClasses.Num(); i++)
	{
		AddMutator(MutatorClasses[i]);
	}

	if (BaseMutator)
	{
		BaseMutator->InitGame(MapName, Options, ErrorMessage);
	}


	for (TActorIterator<AActor> It(GetWorld(), AActor::StaticClass()); It; ++It)
	{
		AActor* Actor = *It;
		if (!Actor->IsPendingKill())
		{
			// Some classes can't be removed via mutators
			bool bIsValidClass = !Actor->IsA(ALevelScriptActor::StaticClass()) && !Actor->IsA(ASMutator::StaticClass());
			// Static actors can't be removed.
			bool bIsRemovable = Actor->GetRootComponent() && Actor->GetRootComponent()->Mobility != EComponentMobility::Static;

			if (bIsValidClass && bIsRemovable)
			{
				// a few type checks being AFTER the CheckRelevance() call is intentional; want mutators to be able to modify, but not outright destroy
				if (!CheckRelevance(Actor) && !Actor->IsA(APlayerController::StaticClass()))
				{
					/* Actors are destroyed if they fail the relevance checks */
					Actor->Destroy();
				}
			}
		}
	}

	Super::InitGame(MapName, Options, ErrorMessage);
}


bool ASGameMode::CheckRelevance_Implementation(AActor* Other)
{
	/* Execute the first in the mutator chain */
	if (BaseMutator)
	{
		return BaseMutator->CheckRelevance(Other);
	}

	return true;
}


void ASGameMode::AddMutator(TSubclassOf<ASMutator> MutClass)
{
	ASMutator* NewMut = GetWorld()->SpawnActor<ASMutator>(MutClass);
	if (NewMut)
	{
		if (BaseMutator == nullptr)
		{
			BaseMutator = NewMut;
		}
		else
		{
			// Add as child in chain
			BaseMutator->NextMutator = NewMut;
		}
	}
}


void ASGameMode::OnZombieDefeated()
{
	ZombiesRemaining--;

	UE_LOG(LogTemp, Log, TEXT("Zombie defeated. Remaining: %d"), ZombiesRemaining);

	if (ZombiesRemaining <= 0)
	{
		OnWaveCompleted();
	}
}


void ASGameMode::OnWaveCompleted()
{
	UE_LOG(LogTemp, Log, TEXT("Wave completed for Level %d"), CurrentLevel);

	if (CurrentLevel < 3) // Example: 3 levels in total
	{
		CurrentLevel++;
		StartLevel(CurrentLevel); // Start the next level
	}
	else
	{
		UE_LOG(LogTemp, Log, TEXT("Game Completed!"));
		EndGame(); // Trigger custom endgame logic
	}
}

void ASGameMode::EndGame()
{
	UE_LOG(LogTemp, Log, TEXT("Game Over. Displaying End Screen..."));
	// Implement endgame logic, such as showing UI or stopping gameplay
}


