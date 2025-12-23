// Simple spatial hash for actor neighbor queries
#pragma once

#include "CoreMinimal.h"

class AActor;

class SpatialHash
{
public:
    SpatialHash(float InCellSize = 500.f);
    ~SpatialHash();

    void Insert(AActor* Actor);
    void Remove(AActor* Actor);
    void Update(AActor* Actor);

    void QueryRadius(const FVector& Position, float Radius, TArray<AActor*>& OutActors) const;

private:
    float CellSize;

    // Map cell key -> list of actors (weak ptrs)
    TMap<int64, TArray<TWeakObjectPtr<AActor>>> Cells;
    TMap<TWeakObjectPtr<AActor>, int64> ActorToCell;

    void PosToCoords(const FVector& Pos, int32& OutX, int32& OutY, int32& OutZ) const;
    int64 MakeKey(int32 X, int32 Y, int32 Z) const;
};
