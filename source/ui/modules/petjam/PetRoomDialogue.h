#pragma once
#include "PetStories.h"

namespace y2k::petjam
{
// The dial and all five LED arrangements share a gym. The existing
// traffic key is retained for saved styles and old gallery bookmarks.
inline PetStory roomDialogue (int room, const RoomMotion& m, int turn, bool zh,
                              const RoomCue& cue, bool frozen = false)
{
    using Act = RoomMotion::Activity;
    if (room == 0 && frozen)
    {
        auto s = petStory (room, m, turn, zh, &cue);
        s.line = zh ? "星星冻在网里啦！" : "My star froze!";
        return s;
    }
    if (room != 1) return petStory (room, m, turn, zh, &cue);
    const char* title = zh ? "VU 健身房" : "VU Gym";
    if (m.play != Play::traffic && cue.play != Play::traffic)
    {
        if (m.activity == Act::balance)
        {
            if (turn % 3 == 0) return {title, zh ? "针尖平衡，稳住！" : "Needle balance!"};
            if (std::abs (m.cueStep) == 2) return {title, zh ? "哇！差点劈叉！" : "Whoa! The splits!"};
            return {title, zh ? (turn % 2 ? "别晃呀，我在练核心" : "气泡回中间，满分！")
                              : (turn % 2 ? "Core workout!" : "Bubble on target!")};
        }
        if (m.activity == Act::walk)
            return {title, zh ? "今天练针尖平衡！" : "Balance drill next!"};
        return {title, nullptr};
    }
    if (m.play != Play::traffic || m.propFrame == 0) return {title, nullptr};
    if (! m.live)
        return {title, m.propFrame == 1 ? (zh ? "来首歌，陪我热身？" : "A warm-up track?") : nullptr};
    struct Drill { const char* zh; const char* en; };
    static constexpr Drill cues[][3] = {
        {{"灯带跑步机，开跑！","LED treadmill, go!"},{"冲呀，终点小旗！","Race to the flag!"},{"跑步机慢点，呼…","Slow down, belt!"}},
        {{"灯块壶铃，举起来！","LED kettlebell curl!"},{"谁又加了一格？","Who added a block?"},{"呼，放轻一点…","Easy on the drop!"}},
        {{"灯阶跳高，蹲低低！","Squat for a jump!"},{"再蹦高一格！","One step higher!"},{"轻轻落地，嘘～","Soft landing!"}},
        {{"左右拉力带，拉开！","Stretch both bands!"},{"别把我弹走呀！","Don't fling me!"},{"慢慢松，嘘…","Release slowly!"}},
        {{"细线跳绳，预备！","Skipping rope ready!"},{"一圈，两圈！","One skip, two!"},{"呼，没绊到！","No tangles!"}}
    };
    const int style = std::clamp (m.style, 0, 4);
    const int beat = m.propFrame == 1 ? 0 : m.propFrame == 4 || m.propFrame == 3 ? 2 : 1;
    const auto& say = cues[style][beat];
    return {title, zh ? say.zh : say.en};
}

}
