#pragma once

#include "CoreMinimal.h"
#include <atomic>

/** #135, #570: how far the render thread is with the frames of a world, as world times. "Was this drawn in the last frame?" can only be
    asked about a frame that the render thread has finished: when it is behind the game, the answer for the last frame is not there yet. */
struct FLiberaRenderedFrames
{
    /** Game thread: the last frame that has a view. */
    void Issue(double time) { Issued = time; }

    /** Render thread: a view of this frame begins. All views of the frame before it have been drawn. */
    void Begin(double time)
    {
        if (time == Current) return;
        Finished = time < Current ? -1.0 : Current; // back: the world's time began again
        Current = time;
    }

    /** Game thread: what is drawn has this time or a later one. previous: the last frame of the game. Below 0: not known yet. A frame
        without any view is not waited for: nothing was drawn in it. */
    double Newest(double previous, double tolerance) const
    {
        return Issued.load() < previous - tolerance ? previous : FMath::Min(previous, Finished.load());
    }

private:
    double Current = -1;
    std::atomic<double> Issued{-1}, Finished{-1};
};
