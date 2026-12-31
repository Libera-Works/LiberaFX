#pragma once

#include "CoreMinimal.h"
#include "liberafx/LivePreview.h"

#include <deque>
#include <string>
#include <vector>

class ULiberaEffectComponent;

/// What the previewed effect and its preview copies tell the editor: counters (#263), Spawnable Groups (#376), reports (#352, #445) and
/// measured boxes (#413). The live preview library adds them up, writes the message and sends it when it changed.
struct LIBERALIVEPREVIEW_API FLiberaPreviewStatistics final
{
    LiberaLivePreviewStatistics View{}; // points into the members below

    void Read(TConstArrayView<const ULiberaEffectComponent*> effects);

private:
    std::deque<std::string> Texts; // a deque: they stay where they are
    std::vector<LiberaLivePreviewCounter> Counters;
    std::vector<LiberaLivePreviewGroup> Groups;
    std::vector<LiberaLivePreviewBox> Boxes;
    std::vector<const char*> Reports;
};
