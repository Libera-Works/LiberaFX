#pragma once
#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

#include <atomic>

// #388: data that the game thread writes in each frame and the render thread reads a little later. Take() gives one that nobody
// holds any more, with the memory it had; a new one is made only while all are in use, so two or three stay for each draw.
// Whoever reads one holds a shared pointer to it. Game thread.
template<class T> class TLiberaKeptData
{
public:
    TSharedRef<T, ESPMode::ThreadSafe> Take()
    {
        for (const auto& item : Items)
            if (item.GetSharedReferenceCount() == 1)
            {
                // The last reader let go of it: what it did with the data comes before what is written now.
                std::atomic_thread_fence(std::memory_order_acquire);
                return item;
            }
        return Items.Add_GetRef(MakeShared<T, ESPMode::ThreadSafe>());
    }
    int32 Num() const { return Items.Num(); }

private:
    TArray<TSharedRef<T, ESPMode::ThreadSafe>, TInlineAllocator<3>> Items;
};
