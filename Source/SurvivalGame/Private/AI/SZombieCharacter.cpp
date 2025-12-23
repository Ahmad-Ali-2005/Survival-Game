
#include "AI/SZombieCharacter.h"
#include "AI/SZombieAIController.h"
#include "Player/SCharacter.h"
#include "Player/SBaseCharacter.h"
#include "AI/SBotWaypoint.h"
#include "Player/SPlayerState.h"
/* AI Include */
#include "Perception/PawnSensingComponent.h"
#include "GameFramework/Character.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/NavMovementComponent.h"
#include "Components/AudioComponent.h"
#include "SurvivalGame/SurvivalGame.h"
#include "GameFramework/PawnMovementComponent.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundCue.h"

#include "Items/SWeapon.h"

// For adding mesh programmatically
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
// #include "ConstructorHelpers.h"

// Sets default values
ASZombieCharacter::ASZombieCharacter(const class FObjectInitializer &ObjectInitializer)
	: Super(ObjectInitializer)
{
	/* Note: We assign the Controller class in the Blueprint extension of this class
		Because the zombie AIController is a blueprint in content and it's better to avoid content references in code.  */
	/*AIControllerClass = ASZombieAIController::StaticClass();*/

	/* Our sensing component to detect players by visibility and noise checks. */
	PawnSensingComp = CreateDefaultSubobject<UPawnSensingComponent>(TEXT("PawnSensingComp"));
	PawnSensingComp->SetPeripheralVisionAngle(60.0f);
	PawnSensingComp->SightRadius = 2000;
	PawnSensingComp->HearingThreshold = 600;
	PawnSensingComp->LOSHearingThreshold = 1200;

	////////// Adding the mesh

	//// Load and assign the skeletal mesh
	// static ConstructorHelpers::FObjectFinder<USkeletalMesh> ZombieMesh(TEXT("SkeletalMesh'/Game/ZombieCharacters/Zombie1/Girlscout_T_Masuyama.Girlscout_T_Masuyama'"));
	// if (ZombieMesh.Succeeded())
	//{
	//	//UE_LOG(log, _CRT_WARNING_MESSAGE, "Mesh Assigning succeeded. ");
	//	GetMesh()->SetSkeletalMesh(ZombieMesh.Object);
	// }

	//// Load and assign the physics asset
	// static ConstructorHelpers::FObjectFinder<UPhysicsAsset> ZombiePhysics(TEXT("/Game/Path/To/YourPhysicsAsset.YourPhysicsAsset"));
	// if (ZombiePhysics.Succeeded())
	//{
	//	GetMesh()->SetPhysicsAsset(ZombiePhysics.Object);
	// }

	//// Set additional mesh properties
	// GetMesh()->SetRelativeLocation(FVector(0.0f, 0.0f, -GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
	// GetMesh()->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));

	/* Ignore this channel or it will absorb the trace impacts instead of the skeletal mesh */
	GetCapsuleComponent()->SetCollisionResponseToChannel(COLLISION_WEAPON, ECR_Ignore);
	GetCapsuleComponent()->SetCapsuleHalfHeight(96.0f, false);
	GetCapsuleComponent()->SetCapsuleRadius(42.0f);

	/* These values are matched up to the CapsuleComponent above and are used to find navigation paths */
	GetMovementComponent()->NavAgentProps.AgentRadius = 42;
	GetMovementComponent()->NavAgentProps.AgentHeight = 192;

	AudioLoopComp = CreateDefaultSubobject<UAudioComponent>(TEXT("ZombieLoopedSoundComp"));
	AudioLoopComp->bAutoActivate = false;
	AudioLoopComp->bAutoDestroy = false;
	AudioLoopComp->SetupAttachment(RootComponent);

	Health = 100;
	MeleeDamage = 24.0f;
	SprintingSpeedModifier = 3.0f;

	/* By default we will not let the AI patrol, we can override this value per-instance. */
	BotType = EBotBehaviorType::Passive;
	SenseTimeOut = 2.5f;

	/* Note: Visual Setup is done in the AI/ZombieCharacter Blueprint file */
	// Set default vulnerable ammo type
	int32 RandomIndex = FMath::RandRange(0, 4); // Generates 0, 1, or 2
	EAmmoType RandomAmmoType = static_cast<EAmmoType>(RandomIndex);
	SetVulnerableAmmoType(RandomAmmoType);
}

void ASZombieCharacter::BeginPlay()
{
	Super::BeginPlay();

	/* This is the earliest moment we can bind our delegates to the component */
	if (PawnSensingComp)
	{
		PawnSensingComp->OnSeePawn.AddDynamic(this, &ASZombieCharacter::OnSeePlayer);
		PawnSensingComp->OnHearNoise.AddDynamic(this, &ASZombieCharacter::OnHearNoise);
	}

	// BroadcastUpdateAudioLoop(bSensedTarget);

	/* Assign a basic name to identify the bots in the HUD. */
	ASPlayerState *PS = Cast<ASPlayerState>(GetPlayerState());
	if (PS)
	{
		PS->SetPlayerName("Bot");
		PS->SetIsABot(true);
	}

	// Register this zombie with the game mode spatial hash for neighbor queries
	ASGameMode* GameMode = Cast<ASGameMode>(GetWorld()->GetAuthGameMode());
	if (GameMode)
	{
		GameMode->RegisterZombie(this);
	}
}

void ASZombieCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	/* Check if the last time we sensed a player is beyond the time out value to prevent bot from endlessly following a player. */
	if (bSensedTarget && (GetWorld()->TimeSeconds - LastSeenTime) > SenseTimeOut && (GetWorld()->TimeSeconds - LastHeardTime) > SenseTimeOut)
	{
		ASZombieAIController *AIController = Cast<ASZombieAIController>(GetController());
		if (AIController)
		{
			bSensedTarget = false;
			/* Reset */
			AIController->SetTargetEnemy(nullptr);

			/* Stop playing the hunting sound */
			// BroadcastUpdateAudioLoop(false);
		}

		// Update our position in the spatial hash so queries remain accurate
		ASGameMode* GameMode = Cast<ASGameMode>(GetWorld()->GetAuthGameMode());
		if (GameMode)
		{
			GameMode->UpdateZombiePosition(this);
		}

		// Simple separation: avoid overlapping other zombies using spatial hash for neighbor queries
		const float SeparationRadius = 120.f;
		if (GameMode)
		{
			TArray<ASZombieCharacter*> NearbyZ;
			GameMode->GetNearbyZombies(GetActorLocation(), SeparationRadius, NearbyZ);
			for (ASZombieCharacter* Other : NearbyZ)
			{
				if (!Other || Other == this) continue;
				FVector Dir = GetActorLocation() - Other->GetActorLocation();
				Dir.Z = 0.f;
				float Dist = Dir.Size();
				if (Dist > 0.f && Dist < SeparationRadius)
				{
					FVector Push = Dir.GetSafeNormal() * (SeparationRadius - Dist) * 0.08f;
					SetActorLocation(GetActorLocation() + Push, true);
				}
			}
		}
	}
}

void ASZombieCharacter::OnSeePlayer(APawn *Pawn)
{
	if (!IsAlive())
	{
		return;
	}

	if (!bSensedTarget)
	{
		// BroadcastUpdateAudioLoop(true);
	}

	/* Keep track of the time the player was last sensed in order to clear the target */
	LastSeenTime = GetWorld()->GetTimeSeconds();
	bSensedTarget = true;

	ASZombieAIController *AIController = Cast<ASZombieAIController>(GetController());
	ASBaseCharacter *SensedPawn = Cast<ASBaseCharacter>(Pawn);
	if (AIController && SensedPawn->IsAlive())
	{
		AIController->SetTargetEnemy(SensedPawn);
	}
}

void ASZombieCharacter::OnHearNoise(APawn *PawnInstigator, const FVector &Location, float Volume)
{
	if (!IsAlive())
	{
		return;
	}

	if (!bSensedTarget)
	{
		// BroadcastUpdateAudioLoop(true);
	}

	bSensedTarget = true;
	LastHeardTime = GetWorld()->GetTimeSeconds();

	ASZombieAIController *AIController = Cast<ASZombieAIController>(GetController());
	if (AIController)
	{
		AIController->SetTargetEnemy(PawnInstigator);
	}
}

void ASZombieCharacter::PerformMeleeStrike(AActor *HitActor)
{
	if (HitActor && HitActor != this && IsAlive())
	{
		ACharacter *OtherPawn = Cast<ACharacter>(HitActor);
		if (OtherPawn)
		{
			ASPlayerState *MyPS = Cast<ASPlayerState>(GetPlayerState());
			ASPlayerState *OtherPS = Cast<ASPlayerState>(OtherPawn->GetPlayerState());

			if (MyPS && OtherPS)
			{
				if (MyPS->GetTeamNumber() == OtherPS->GetTeamNumber())
				{
					/* Do not attack other zombies. */
					return;
				}

				/* Set to prevent a zombie to attack multiple times in a very short time */
				LastMeleeAttackTime = GetWorld()->GetTimeSeconds();

				FPointDamageEvent DmgEvent;
				DmgEvent.DamageTypeClass = PunchDamageType;
				DmgEvent.Damage = MeleeDamage;

				HitActor->TakeDamage(DmgEvent.Damage, DmgEvent, GetController(), this);
			}
		}
	}
}

void ASZombieCharacter::SetBotType(EBotBehaviorType NewType)
{
	BotType = NewType;

	ASZombieAIController *AIController = Cast<ASZombieAIController>(GetController());
	if (AIController)
	{
		AIController->SetBlackboardBotType(NewType);
	}

	// BroadcastUpdateAudioLoop(bSensedTarget);
}

UAudioComponent *ASZombieCharacter::PlayCharacterSound(USoundCue *CueToPlay)
{
	if (CueToPlay)
	{
		return UGameplayStatics::SpawnSoundAttached(CueToPlay, RootComponent, NAME_None, FVector::ZeroVector, EAttachLocation::SnapToTarget, true);
	}

	return nullptr;
}

void ASZombieCharacter::PlayHit(float DamageTaken, struct FDamageEvent const &DamageEvent, APawn *PawnInstigator, AActor *DamageCauser, bool bKilled)
{
	Super::PlayHit(DamageTaken, DamageEvent, PawnInstigator, DamageCauser, bKilled);

	/* Stop playing the hunting sound */
	if (AudioLoopComp && bKilled)
	{
		AudioLoopComp->Stop();
	}
}

void ASZombieCharacter::SimulateMeleeStrike_Implementation()
{
	PlayAnimMontage(MeleeAnimMontage);
	PlayCharacterSound(SoundAttackMelee);
}

bool ASZombieCharacter::IsSprinting() const
{
	/* Allow a zombie to sprint when he has seen a player */
	return bSensedTarget && !GetVelocity().IsZero();
}

EAmmoType ASZombieCharacter::GetVulnerableAmmoType() const
{
	return VulnerableAmmoType;
}

void ASZombieCharacter::SetVulnerableAmmoType(EAmmoType NewType)
{
	VulnerableAmmoType = NewType;
}

bool ASZombieCharacter::Die(float KillingDamage, FDamageEvent const& DamageEvent, AController* Killer, AActor* DamageCauser)
{
	if (!Super::Die(KillingDamage, DamageEvent, Killer, DamageCauser))
	{
		return false;
	}

	// Unregister from spatial hash and notify game mode about the zombie's death
	ASGameMode* GameMode = Cast<ASGameMode>(GetWorld()->GetAuthGameMode());
	if (GameMode)
	{
		GameMode->UnregisterZombie(this);
		GameMode->OnZombieDefeated();
	}

	return true;
}
