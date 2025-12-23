#include "Structures/SpatialHash.h"
#include "GameFramework/Actor.h"

SpatialHash::SpatialHash(float InCellSize)
    : CellSize(FMath::Max(1.0f, InCellSize))
{
}

SpatialHash::~SpatialHash()
{
    Cells.Empty();
    ActorToCell.Empty();
}

void SpatialHash::PosToCoords(const FVector& Pos, int32& OutX, int32& OutY, int32& OutZ) const
{
    OutX = FMath::FloorToInt(Pos.X / CellSize);
    OutY = FMath::FloorToInt(Pos.Y / CellSize);
    OutZ = FMath::FloorToInt(Pos.Z / CellSize);
}

int64 SpatialHash::MakeKey(int32 X, int32 Y, int32 Z) const
{
    // pack three 21-bit signed integers into a 63-bit key
    int64 ix = (int64)(X & 0x1FFFFF);
    int64 iy = (int64)(Y & 0x1FFFFF);
    int64 iz = (int64)(Z & 0x1FFFFF);
    return (ix << 42) | (iy << 21) | iz;
}

void SpatialHash::Insert(AActor* Actor)
{
    if (!Actor) return;
    const FVector Pos = Actor->GetActorLocation();
    int32 x, y, z;
    PosToCoords(Pos, x, y, z);
    int64 key = MakeKey(x, y, z);
    TArray<TWeakObjectPtr<AActor>>& Cell = Cells.FindOrAdd(key);
    if (!Cell.Contains(Actor))
    {
        Cell.Add(Actor);
        ActorToCell.Add(Actor, key);
    }
}

void SpatialHash::Remove(AActor* Actor)
{
    if (!Actor) return;
    TWeakObjectPtr<AActor> WeakA(Actor);
    int64* KeyPtr = ActorToCell.Find(WeakA);
    if (KeyPtr)
    {
        int64 key = *KeyPtr;
        if (TArray<TWeakObjectPtr<AActor>>* Cell = Cells.Find(key))
        {
            Cell->Remove(Actor);
            if (Cell->Num() == 0)
            {
                Cells.Remove(key);
            }
        }
        ActorToCell.Remove(WeakA);
    }
    else
    {
        // Actor not tracked; do a safe scan and remove if found
        for (auto It = Cells.CreateIterator(); It; ++It)
        {
            It.Value().Remove(Actor);
        }
        ActorToCell.Remove(WeakA);
    }
}

void SpatialHash::Update(AActor* Actor)
{
    if (!Actor) return;
    const FVector Pos = Actor->GetActorLocation();
    int32 x, y, z;
    PosToCoords(Pos, x, y, z);
    int64 newKey = MakeKey(x, y, z);

    TWeakObjectPtr<AActor> WeakA(Actor);
    int64* oldKeyPtr = ActorToCell.Find(WeakA);
    if (oldKeyPtr && *oldKeyPtr == newKey)
    {
        return; // still in same cell
    }

    // remove from old cell
    if (oldKeyPtr)
    {
        if (TArray<TWeakObjectPtr<AActor>>* OldCell = Cells.Find(*oldKeyPtr))
        {
            OldCell->Remove(Actor);
            if (OldCell->Num() == 0)
            {
                Cells.Remove(*oldKeyPtr);
            }
        }
    }

    // add to new cell
    TArray<TWeakObjectPtr<AActor>>& NewCell = Cells.FindOrAdd(newKey);
    NewCell.AddUnique(Actor);
    ActorToCell.Add(WeakA, newKey);
}

void SpatialHash::QueryRadius(const FVector& Position, float Radius, TArray<AActor*>& OutActors) const
{
    OutActors.Reset();
    if (Radius <= 0.f) return;

    int32 minX, minY, minZ, maxX, maxY, maxZ;
    PosToCoords(Position - FVector(Radius), minX, minY, minZ);
    PosToCoords(Position + FVector(Radius), maxX, maxY, maxZ);

    const float RadiusSq = Radius * Radius;

    for (int32 x = minX; x <= maxX; ++x)
    {
        for (int32 y = minY; y <= maxY; ++y)
        {
            for (int32 z = minZ; z <= maxZ; ++z)
            {
                int64 key = MakeKey(x, y, z);
                const TArray<TWeakObjectPtr<AActor>>* Cell = Cells.Find(key);
                if (!Cell) continue;
                for (const TWeakObjectPtr<AActor>& WeakA : *Cell)
                {
                    AActor* A = WeakA.Get();
                    if (!A) continue;
                    if ((A->GetActorLocation() - Position).SizeSquared() <= RadiusSq)
                    {
                        OutActors.AddUnique(A);
                    }
                }
            }
        }
    }
}
