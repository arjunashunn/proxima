#pragma once

#include "CoreMinimal.h"

class FProximaThreatSources
{
public:
    void Add(UObject* Source) { Sources.Add(TWeakObjectPtr<UObject>(Source)); }
    void Remove(UObject* Source) { Sources.Remove(TWeakObjectPtr<UObject>(Source)); }
    bool Contains(UObject* Source) const { return Sources.Contains(TWeakObjectPtr<UObject>(Source)); }
    bool IsEmpty() const { return Sources.IsEmpty(); }
    void Reset() { Sources.Reset(); }

    void PruneInvalid()
    {
        for (auto It = Sources.CreateIterator(); It; ++It)
        {
            if (!It->IsValid())
            {
                It.RemoveCurrent();
            }
        }
    }

private:
    TSet<TWeakObjectPtr<UObject>> Sources;
};
