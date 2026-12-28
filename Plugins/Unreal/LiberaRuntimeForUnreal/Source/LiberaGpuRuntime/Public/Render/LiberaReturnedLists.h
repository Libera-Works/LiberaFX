#pragma once

#include "CoreMinimal.h"

#include <utility>
#include <vector>

/** Lists that the game thread fills and the render thread keeps, one for each command. The render thread gives the list back that a new
    one replaces, so their memory is taken only at the start and when a list grows (#388). */
template <typename List>
class TLiberaReturnedLists
{
public:
    List Take()
    {
        const FScopeLock lock(&Lock);
        if (Spare.empty()) return List();
        auto list = std::move(Spare.back());
        Spare.pop_back();
        return list;
    }
    void Return(List&& list)
    {
        const FScopeLock lock(&Lock);
        Spare.push_back(std::move(list));
    }

private:
    FCriticalSection Lock;
    std::vector<List> Spare;
};
