# SurvivalGame — Code Overview and Algorithms

This document explains the provided source files, key classes, data structures, and algorithms. Files analyzed:

- `Source/SurvivalGame/Private/Components/SCarryObjectComponent.cpp`
- `Source/SurvivalGame/Private/AI/SZombieCharacter.cpp`
- `Source/SurvivalGame/Private/AI/SZombieAIController.cpp`
- `Source/SurvivalGame/Private/AI/BTTask_FindBotWaypoint.cpp`
- `Source/SurvivalGame/Private/AI/SBotWaypoint.cpp`

**Scope:** explain what each file does, show the important functions and flow, list the main data structures and algorithms, and provide notes on extending or testing.

---

**1. High-level architecture**

- Gameplay actors: Zombies (`ASZombieCharacter`), Player characters (not included here), Waypoints (`ASBotWaypoint`).
- AI stack: `ASZombieAIController` uses a `UBehaviorTreeComponent` and `UBlackboardComponent` to run AI logic defined in assets (blueprints/behavior trees). Tasks such as `UBTTask_FindBotWaypoint` push values into the blackboard.
- Utility component: `USCarryObjectComponent` is a component for picking up, rotating, dropping, and throwing physics objects.
- Game-mode integration: `ASZombieCharacter` calls into `ASGameMode` to register/unregister and to obtain neighbor queries (spatial hash usage is in game mode, used here).

---

**2. File-by-file walkthrough**

**`SCarryObjectComponent.cpp`**
Purpose: let a pawn pick up physics-enabled static meshes, hold and rotate them, drop and throw them.

Key methods and flow:
- `Pickup()`
  - If already carrying an actor, calls `Drop()`.
  - Otherwise calls `GetActorInView()` to raycast and find a physics-enabled `UStaticMeshComponent` and then `OnPickup(FocusActor)`.
- `GetActorInView()`
  - Calls the pawn controller's `GetPlayerViewPoint` to get camera location and rotation.
  - Computes a line trace from camera along view vector up to `MaxPickupDistance`.
  - Uses `LineTraceSingleByChannel` (channel `ECC_Visibility`) and checks whether the hit component is a `UStaticMeshComponent` with `IsSimulatingPhysics()` true.
  - Returns the actor if valid.
- `OnPickup(AActor* FocusActor)`
  - If the actor is movable and has a simulating `UStaticMeshComponent`, disables physics and sets collision to `QueryOnly` then attaches the actor to this component.
- `Drop()`
  - Finds the carried actor's `UStaticMeshComponent`, re-enables collision and physics simulation and detaches the actor using `DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform)`.
- `Throw()`
  - Grabs the `UStaticMeshComponent`, calls `Drop()` then computes a direction based on pawn view pitch and applies `AddImpulse(NewRotation.Vector() * 1000, ..., true)` to the mesh (ignores mass).
- Rotation code:
  - `Rotate()` computes `DeltaRot` and calls `RotateActorAroundPoint()`.
  - `RotateActorAroundPoint()` rotates the position vector relative to a rotation point via `AddRotation.RotateVector(Loc)` then composes quaternions `FQuat(RotateActor->GetActorRotation())` and `FQuat(AddRotation)` and sets new location/rotation via `SetActorLocationAndRotation`.

Algorithms and math:
- Raycast/line trace for targeted pickup.
- Rotational math: rotate position vector about a point using `FRotator::RotateVector`, and compose rotations using quaternions to avoid gimbal lock.

Networking notes:
- Component calls `SetIsReplicatedByDefault(true)` in constructor; pickup/drop/throw must be coordinated with server authority in networked games (not shown here).


**`SZombieCharacter.cpp`**
Purpose: zombie NPC behavior and sensing; integrates with AI controller and game mode spatial hash.

Key members and initialization:
- `PawnSensingComp` (`UPawnSensingComponent`) configured with `SightRadius`, `HearingThreshold`, and peripheral vision angle.
- Capsule size and movement nav-agent properties tuned to match character size.
- Audio component `AudioLoopComp` (looping hunting sound control).
- Parameters: `Health`, `MeleeDamage`, `SprintingSpeedModifier`, `SenseTimeOut`, `BotType`.
- Randomized `VulnerableAmmoType` assignment with `FMath::RandRange`.

Lifecycle and sensing:
- `BeginPlay()` binds sensing delegates: `OnSeePawn` and `OnHearNoise`.
- Registers with `ASGameMode` via `GameMode->RegisterZombie(this)` so the game mode can store zombies in a spatial hash for neighbor queries.

Per-frame logic (`Tick`):
- If `bSensedTarget` and time since last seen/heard exceeds `SenseTimeOut`, the zombie clears target in its AIController and stops hunting.
- Updates its position in the spatial hash via `GameMode->UpdateZombiePosition(this)`.
- Simple separation algorithm to avoid overlapping other zombies:
  - Query game mode for nearby zombies (`GetNearbyZombies(GetActorLocation(), SeparationRadius, NearbyZ)`)
  - For each neighbor within radius, compute push vector proportional to (SeparationRadius - Dist) * factor and call `SetActorLocation(GetActorLocation() + Push, true)` (sweep enabled).

Sensing delegates:
- `OnSeePlayer(APawn* Pawn)` and `OnHearNoise(...)` set `bSensedTarget`, store `LastSeenTime/LastHeardTime`, and instruct `ASZombieAIController` to set the enemy via `SetTargetEnemy(...)`.

Combat:
- `PerformMeleeStrike(AActor* HitActor)` checks teams via player states to avoid friendly fire, sets `LastMeleeAttackTime`, constructs `FPointDamageEvent` and calls `TakeDamage` on the target.

Death handling:
- `Die(...)` calls `Super::Die`, then unregisters from spatial hash and notifies game mode `OnZombieDefeated()`.

Algorithms and data/logic used:
- Delegate-driven sensing logic using `UPawnSensingComponent`.
- Temporal timeout for lost-target behavior.
- Spatial-hash based neighbor queries (the spatial hash itself lives in `ASGameMode` — this class just registers, updates, and queries neighbors).
- Separation/repulsion is a simple O(k) neighbor loop where k is number of nearby bots returned by spatial query.

**`SZombieAIController.cpp`**
Purpose: glue between possessed pawn and behavior tree system.

Key functions:
- Constructor sets up `BehaviorComp` (`UBehaviorTreeComponent`) and `BlackboardComp` and key names used in the blackboard.
- `OnPossess(APawn *InPawn)` initializes blackboard from the possessed pawn's `BehaviorTree->BlackboardAsset` and starts the behavior tree. Also calls `SetBlackboardBotType(ZombieBot->BotType)` to set the enumerated type in the blackboard.
- `SetWaypoint`, `SetTargetEnemy`, `GetWaypoint`, `GetTargetEnemy` — helpers that read/write objects to/from the `UBlackboardComponent`.
- `SetBlackboardBotType` sets an enum type value using `SetValueAsEnum`.

Notes:
- The heavy-lifting of AI decisions is done in authored Behavior Tree assets (not in these cpp files).
- The controller exposes blackboard keys as string names and provides typed getters/setters.

**`BTTask_FindBotWaypoint.cpp`**
Purpose: Behavior Tree Task that picks a waypoint for patrol.

Flow in `ExecuteTask`:
- Obtain the AI controller and ensure it exists.
- Call `UGameplayStatics::GetAllActorsOfClass(MyController, ASBotWaypoint::StaticClass(), AllWaypoints)` to collect all waypoints in the level.
- Choose one randomly with `FMath::RandRange(0, AllWaypoints.Num() - 1)`.
- Set the chosen waypoint into the blackboard with `OwnerComp.GetBlackboardComponent()->SetValue<UBlackboardKeyType_Object>(BlackboardKey.GetSelectedKeyID(), NewWaypoint);`

Algorithm notes:
- Random uniform selection among all available waypoints. Complexity: O(n) to list all actors (but `GetAllActorsOfClass` is runtime-heavy if used frequently; caching would be better).

**`SBotWaypoint.cpp`**
Purpose: minimal file (empty include) — likely contains a small actor class used as a waypoint target for patrol.

---

**3. Data structures used (Unreal types & native)**

- `TArray<T>` — dynamic array used (e.g., `TArray<AActor*> AllWaypoints;`, `TArray<ASZombieCharacter*> NearbyZ;`).
  - Use cases: collecting actor lists, neighbor queries.
- `FVector` — 3D vector for positions/offsets.
- `FRotator` — Euler-angle rotation helper; used for view pitch/rotations.
- `FQuat` — quaternion used for rotation composition (avoids gimbal lock when combining rotations).
- `FHitResult` — raycast result structure with hit component and actor references.
- `UStaticMeshComponent`, `USkeletalMeshComponent`, `USceneComponent`, `UAudioComponent`, `UPawnSensingComponent` — engine components used for physics, mesh rendering, sound, and sensing.
- `UBehaviorTreeComponent`, `UBlackboardComponent`, `UBlackboardKeyType_Object` — AI behavior tree & blackboard classes.
- POD/primitive types: floats for timers/speeds, ints for indices.
- `FPointDamageEvent` and damage system primitives used for combat.

Notes on usage patterns:
- Actor/component references are commonly obtained via `GetComponentByClass` or `GetChildComponent(0)` and cast to the expected type.
- `GetAllActorsOfClass` returns a `TArray<AActor*>` to iterate through actors of a given class in the level.

---

**4. Algorithms and their complexity / trade-offs**

- Raycast (line trace) for pickup (`GetActorInView`): O(1) per trace. Very cheap but should be called sparingly (e.g., on input, not every frame unless needed).
- Physics pickup/drop/throw:
  - Disabling physics and attaching to component is straightforward; `AddImpulse` uses physics simulation.
- Rotation around arbitrary point (`RotateActorAroundPoint`): constant-time vector math (rotate vector and quaternion multiplication). Numerically stable when using `FQuat` for rotation composition.
- Behavior tree waypoint selection (`BTTask_FindBotWaypoint`): uses `GetAllActorsOfClass` which scans the level; O(n) where n = number of actors of that class. If the task runs frequently, better to cache waypoint array in game mode or controller.
- Spatial hash neighbor query (invoked indirectly via `ASGameMode::GetNearbyZombies`): complexity depends on the spatial hash; spatial hash provides near-constant time neighbor queries when implemented properly. The local separation loop is O(k) where k is number of nearby neighbors.
- Separation push applied in `Tick`: simple heuristic push proportional to overlap; works for lightweight avoidance but not physically accurate. Using steering behaviors or physics forces could provide more natural motion.

---

**5. Important implementation notes and suggestions**

- Network/replication: `USCarryObjectComponent` sets replication by default. However the pickup/drop/throw actions must be validated and replicated on server authority; consider implementing RPCs (`ServerPickup`, `ServerThrow`, `Multicast*`) and checks for authority.
- Performance: repeatedly calling `GetAllActorsOfClass` in gameplay logic (e.g., every time a bot needs a waypoint) is costly — cache the list once per level load or store a filtered list in game mode.
- Separation: current approach teleports or sweeps actors away from each other. If using NavMesh-driven AI, prefer steering via movement component or use navigation avoidance.
- Physics: `AddImpulse(..., true)` ignores mass — consider mass-aware impulse if desired.
- Behavior Tree: you’ll find most decision-making in the Behavior Tree assets referenced by `ZombieBot->BehaviorTree`. Inspect those blueprints to fully understand AI state transitions.

---

**6. Quick learning checklist (how you can study this code)**

- Read `USCarryObjectComponent` and test pickup/throw in editor to observe physics/collision behavior.
- Open `ASZombieCharacter` Blueprint (AI/ZombieCharacter) to see mesh/animation setup and to find the `BehaviorTree` asset.
- Inspect the Behavior Tree and Blackboard assets referenced by the zombie blueprint — they contain the high-level AI flow.
- Find `ASGameMode` methods `RegisterZombie`, `UpdateZombiePosition`, `GetNearbyZombies`, `UnregisterZombie`, and read/trace how the spatial hash is implemented.
- Add logging (`UE_LOG`) to sensing delegates to understand when `OnSeePawn` and `OnHearNoise` fire.

---

**7. File location of this document**

Saved to: `Source/SurvivalGame/Docs/Code_Overview.md`

---

If you want, I can:
- Expand this doc with sequence diagrams or ASCII flow charts for specific features (pickup flow, sensing + AI flow).
- Generate a shorter cheat-sheet with the key functions and line references.
- Open and annotate the Behavior Tree and GameMode code (if you want deeper detail about the spatial hash queries).

