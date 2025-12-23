# Survival Game

Short Unreal Engine survival shooter featuring AI zombies, weapons, and loot.

Core functionalities:
- Player movement, weapons, and health systems.
- AI controlled zombies using Behavior Trees and Blackboards (`AI/NewZombieBT.uasset`, `AI/NewZombieBlackboard.uasset`).
- Projectile and melee combat, pickup items, and HUD elements.

Data structures and algorithms (high level):
- `TArray` and dynamic arrays: used for actor lists, spawn pools, and inventory.
- `TMap` / hash maps: used for fast lookups (player states, item metadata).
- Object pooling for bullets and effects to minimize allocations and improve performance.
- Behavior Trees + Blackboards for AI decision logic; navigation uses Unreal NavMesh pathfinding (A* under the hood).
- Spatial partitioning (engine-provided optimizations) for collision and queries.

Included in this repo:
- `SurvivalGame.uproject` — project file
- `Config/`, `Source/`, `Content/` — main project folders
- `.gitattributes` — config for Git LFS (tracks large binary assets)
- `.gitignore` — ignores build, binary and intermediate folders

Notes:
- Large binary assets are configured for Git LFS. Run `git lfs install` before pushing if not already enabled.
