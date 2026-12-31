#pragma once
#include "PetRoomMotion.h"

namespace y2k::petjam
{
// Strings are UTF-8 literals with static lifetimes. The overlay decides how
// long to hold a line. No string building or random sampling on repaint.
struct PetStory
{
    const char* room;
    const char* line;
};

namespace stories
{
struct Text
{
    const char* zh;
    const char* en;
    const char* in (bool chinese) const noexcept { return chinese ? zh : en; }
};
struct Set
{
    Text name;
    Text quiet;
};

// An inactive display still belongs to its room. Avoid assumptions about
// why it is quiet: a frozen view and a silent input can look identical.
inline Set theme (Play play) noexcept
{
    switch (play)
    {
        case Play::towers:    return { {"晶石矿洞", "Gem Mine"},       {"我蹲个亮晶晶", "Waiting for gems"} };
        case Play::ski:       return { {"雪山冬令营", "Snow Camp"},     {"等下一场雪呀", "More snow, please!"} };
        case Play::lift:      return { {"登高站", "Climb Club"},       {"等灯亮了再爬", "Waiting for lights"} };
        case Play::rope:      return { {"萤火马戏团", "Glow Circus"},   {"观众都入座了吗", "Everyone seated?"} };
        case Play::cart:      return { {"磁带农场", "Tape Farm"},      {"等这茬声音长大", "Grow, little waves!"} };
        case Play::scarf:     return { {"围巾工坊", "Scarf Shop"},     {"还差一团毛线", "One more yarn ball"} };
        case Play::mirror:    return { {"双影实验室", "Twin Lab"},     {"影子也打盹啦", "My twin is napping"} };
        case Play::spring:    return { {"弹力试验场", "Bounce Lab"},   {"弹簧也要休息", "Springs need naps"} };
        case Play::beam:      return { {"回声钓场", "Echo Pond"},      {"嘘，鱼儿怕吵", "Shh, shy fish!"} };
        case Play::cable:     return { {"接线维修站", "Cable Shop"},   {"我先理理线头", "Untangling cables"} };
        case Play::keys:      return { {"八音盒工坊", "Music Box"},    {"给我一个音嘛", "One note, please!"} };
        case Play::metronome: return { {"报时钟楼", "Bell Tower"},     {"等你给个拍子", "Count me in?"} };
        case Play::record:    return { {"录音棚", "Studio"},          {"先来排练一遍", "Just a rehearsal"} };
        case Play::fan:       return { {"机箱急救站", "PC Clinic"},    {"等小机器报到", "Next patient?"} };
        case Play::gadget:    return { {"文具铺", "Desk Shop"},       {"今天试哪一件", "What shall we try?"} };
        case Play::tape:      return { {"点歌台", "Song Booth"},      {"下一首听什么", "Your next song?"} };
        case Play::stamp:     return { {"唱片签售会", "Record Party"}, {"等主角来登场", "Where is our star?"} };
        case Play::orbit:     return { {"星际游乐园", "Space Park"},   {"等星星开园啦", "Waiting for stars"} };
        case Play::chrome:    return { {"液铬逃生舱", "Chrome Trap"},  {"这回我绕着走", "Taking a detour"} };
        case Play::prism:     return { {"分身魔术屋", "Magic Booth"},  {"分身还在后台", "Twins backstage"} };
        default:              return { {}, {} };
    }
}

inline Text stars (const RoomMotion& m, int turn) noexcept
{
    using A = RoomMotion::Activity;
    if (m.netStep == 5 || m.activity == A::cheer)
    {
        if (m.stars == 3) return {"三颗连成星座啦", "Three make a sky!"};
        if (m.stars == 2) return {"还差一颗凑三颗", "One more for three!"};
        return {"第一颗，装好啦", "My first star!"};
    }
    if (m.netStep == 4) return {"小星星别溜呀", "Stay put, star!"};
    if (m.activity == A::notice)
        return m.netSide < 0 ? Text {"左边那颗归我", "Dibs on the left!"}
                             : Text {"右边有颗星星", "Star on the right!"};
    if (m.activity == A::idle)
        return turn % 2 ? Text {"罐子还装得下", "Room for more!"}
                        : Text {"等一颗流星呀", "Wish on a star?"};
    return {};
}

inline Text speakers (const RoomMotion& m, int turn) noexcept
{
    using A = RoomMotion::Activity;
    if (m.activity == A::drum)
    {
        if (m.accent[0] || m.accent[1])
            return turn % 2 ? Text {"镲片响，眼睛眯", "Crash! Eyes shut!"}
                            : Text {"这拍加个重音", "Big hit right here!"};
        return turn % 2 ? Text {"跟我数，咚哒哒", "Count it! Dum da da"}
                        : Text {"小鼓也要跟上", "Keep up, tiny drum!"};
    }
    if (m.activity == A::jump) return {"鼓手弹起来啦", "Bouncy drummer!"};
    if (m.activity == A::run) return {"先踩踩鼓点", "Warming up!"};
    if (m.activity == A::idle || m.activity == A::rest) return {"鼓手歇一小拍", "One beat off!"};
    return {};
}

inline Text act (const RoomMotion& m, int turn, const RoomCue* cue) noexcept
{
    const bool hit = m.propFrame == 2, done = m.propFrame == 3, recoil = m.propFrame == 4;
    const int z = m.zone, s = m.style, v = m.variant;
    const bool other = (turn & 1) != 0;
    const auto pair = [other] (Text a, Text b) { return other ? b : a; };
    const auto beat = [hit, done, recoil] (Text a, Text b) { return hit || done || recoil ? b : a; };
    switch (m.play)
    {
        case Play::towers:
            if (s >= 20)
                return beat ({"碎矿飞来，举盾", "Shield up! Chips!"},
                             {"叮！挡住一颗", "Clink! Blocked it!"});
            if (s >= 10)
                return beat ({"洞顶在掉矿渣", "Falling rock chips!"},
                             {"还好伞够硬", "One tough umbrella!"});
            if (s == 2 || s == 5)
            {
                if (m.cueStep == 3) return {"满格，拔电池", "Full! Unplug!"};
                return m.cueStep == 2 ? Text {"再充一小格", "One more bar!"}
                                     : Text {"借点矿脉里的电", "Mining for volts!"};
            }
            if (m.cueStep == 1) return pair ({"这一峰有矿", "Gems in this peak!"}, {"小镐头，开工", "Pickaxe, go!"});
            if (m.cueStep == 2) return {"当当，敲开啦", "Crack! It's open!"};
            if (s == 6) return {"两面都闪的矿", "Both sides shine!"};
            if (s == 3 || s == 4) return {"这颗矿自己发光", "A glowing gem!"};
            return {"挖到亮晶晶啦", "I dug up a gem!"};

        case Play::ski:
            switch (s)
            {
                case 0: return beat ({"雪球追来啦", "Snowball behind!"}, {"雪板快刹车呀", "Skis, stop!"});
                case 1: return beat ({"山顶风好大", "Windy up here!"}, {"围巾系成蝴蝶结", "A bow on my scarf!"});
                case 2: return beat ({"沿雪脊冲呀", "Race the ridge!"}, {"差点变成雪球", "Almost a snowball!"});
                case 3: return beat ({"山风，托住风筝", "Lift my kite!"}, {"是风筝在放我", "My kite flew me!"});
                case 4: return beat ({"捡星光点盏灯", "Gathering starlight"}, {"照亮下山的路", "Lighting our way!"});
                default: return beat ({"冰砖一块块垒", "Stack the ice!"}, {"哎，我的冰屋", "My wobbly igloo!"});
            }

        case Play::lift:
            if (s != 0)
            {
                if (recoil) return {"成绩贴脸上啦", "My face got a grade!"};
                if (m.propFrame == 5) return {"让我撕下这张票", "Tear here, right?"};
                if (done) return {"登高票收好啦", "Climb ticket saved!"};
                if (hit) return {"哇，票冲我来了", "Incoming ticket!"};
                if (cue && cue->pattern[0]) return {"红票，冲过顶啦", "Red! Over the top!"};
                if (s == 2) return {"侧着接登高票", "Sideways catch!"};
                if (z == 10) return {"刚爬了多高呀", "How high just now?"};
                if (z == 11) return {"看看这几秒爬多高", "How far in a tick?"};
                if (z == 12) return {"来张全程成绩单", "My whole climb!"};
                if (z == 13) return {"最高爬到哪儿", "My highest point?"};
                return {"平均爬了多高", "My average height?"};
            }
            if (v == 3) return {"哎哟，滑梯模式", "Oops! It's a slide!"};
            if (v == 2) return {"哪格灯先亮呀", "Which rung lights?"};
            if (done) return {"着地，腿软啦", "Wobbly landing!"};
            if (m.activity == RoomMotion::Activity::walk) return {"找架亮灯的梯子", "Find the lit steps!"};
            if (z == 4 || z == 6) return pair ({"左梯，我来啦", "Left ladder, hi!"}, {"左边再上一格", "One up on the left"});
            if (z == 5 || z == 7) return pair ({"挑战右边这架", "Right ladder, go!"}, {"右边还有一格", "One more on right!"});
            if (z == 1) return pair ({"这格灯闪得好快", "Fast little lights!"}, {"趁亮再爬一格", "Up while it's lit!"});
            if (z == 2) return pair ({"等我爬过这几格", "A few more rungs!"}, {"别急，慢慢上", "One step at a time"});
            return pair ({"这梯子可真长", "One long ladder!"}, {"一格、一格爬", "Rung by rung!"});

        case Play::rope:
            if (s == 1)
            {
                if (done) return {"散场啦，飞走吧", "Fly free, fireflies!"};
                return beat ({"小萤火，来彩排", "Firefly rehearsal!"}, {"亮点钻进瓶啦", "A jar of light!"});
            }
            if (s == 2)
                return beat ({"看我绕个八字", "Figure eight time!"}, {"两圈别打结呀", "Two loops, no knot!"});
            return pair ({"看我走发光绳", "My glow wire act!"}, {"绳子还会打波浪", "A wiggly wire!"});

        case Play::cart:
            if (done) return z == 2 ? Text {"卷盘带丰收啦", "Reel harvest!"} : Text {"收了满车磁带", "A cart full of tape!"};
            if ((s & 2) != 0) return z == 2 ? Text {"竖着卷成大盘带", "Reel it upright!"} : Text {"竖着收进磁带盒", "Pack it upright!"};
            if (z == 2) return beat ({"这垄长出卷盘啦", "A row of reels!"}, {"卷呀卷，别缠车", "Reel, don't tangle!"});
            if (z == 1) return beat ({"这垄留给盒带", "Cassette crop!"}, {"剪一段装进盒", "Pack that strip!"});
            return beat ({"开小车收波形", "Harvesting waves!"}, {"收割机吃饱啦", "My cart is full!"});

        case Play::scarf:
            if (z == 1) return beat ({"滚筒蘸点颜色", "Ink the roller!"}, {"把波纹印上去", "Print the waves!"});
            if (z == 2) return beat ({"一排小孔当花边", "Punch a lace edge!"}, {"咔哒，又一个洞", "Click! Another hole"});
            if (z == 3) return beat ({"把两块布缝好", "Stitch both panels"}, {"慢点，别扯线", "Easy on that yarn!"});
            if ((s & 7) == 3 || (s & 7) == 5)
                return beat ({"线头跑哪儿啦", "Where's the end?"}, {"打个结就暖和啦", "Tie a cozy knot!"});
            return beat ({"借根线织围巾", "One strand, please"}, {"再织一圈给你", "One row for you!"});

        case Play::mirror:
            if (z == 2)
            {
                if (! cue) return {"我来对对暗号", "Match the flags!"};
                return cue->value >= .5f ? Text {"同拍，亮绿旗", "In sync! Green!"}
                                         : Text {"唱反调，举红旗", "Out of sync! Red!"};
            }
            if (z == 3) return beat ({"量量影子有多宽", "How wide, twin?"}, {"卷尺要弹回来了", "Tape snaps back!"});
            if (z == 4)
            {
                if (cue && cue->bias < -.13f) return {"左盘沉，我来扶", "Left side's heavy!"};
                if (cue && cue->bias > .13f) return {"右盘要沉下去啦", "Right side's heavy!"};
                return {"看两边一样重吗", "Do both weigh alike?"};
            }
            if (cue && cue->value <= .62f)
                return pair ({"影子慢半拍啦", "My twin's late!"}, {"哎呀，碰了个空", "We missed!"});
            return s == 1 ? Text {"怎么又多一个我", "Yet another me?"}
                          : beat ({"影子，跟我来", "Copy me, twin!"}, {"啪，碰到啦", "Tap! We match!"});

        case Play::spring:
            if (z == 1 || z == 2)
                return hit ? Text {"咚！弹得真高", "Boing! So high!"}
                           : (z == 1 ? Text {"敲敲左边试弹力", "Tap the left pad!"} : Text {"换右边试一锤", "Tap the right pad!"});
            if (z == 3 || z == 4)
                return hit ? Text {"砝码把我也压扁啦", "It squashed me too!"}
                           : (z == 3 ? Text {"左边加颗砝码", "Load the left pad!"} : Text {"右边放颗砝码", "Load the right pad!"});
            if (z == 5) return beat ({"轻轻压一下", "A little push"}, {"弹簧顶我一下", "It pushed back!"});
            if (z == 6) return beat ({"压久点试试", "Hold it down..."}, {"慢慢弹回来啦", "Slow bounce back!"});
            if (z == 7) return beat ({"弹簧能蹦多高", "How high this time?"}, {"蹦得比我高", "Higher than me!"});
            if (z == 8) return {"把弹跳画成线", "Tracing each bounce"};
            if (z == 9) return {"把弹跳印下来", "Printing bounces!"};
            if (z == 10) return pair ({"试试大鼓的弹性", "Bass drum test!"}, {"鼓皮把我弹开啦", "Bounced off!"});
            if (z == 11) return {"小鼓回弹好快", "Snare snaps back!"};
            if (z == 12) return {"镲片还在颤呢", "Wobbly cymbal!"};
            return {"来测测弹力", "Check the bounce!"};

        case Play::beam:
            if ((cue && ! cue->anchored) || m.activity == RoomMotion::Activity::rest)
                return beat ({"水面好安静呀", "So still out here"}, {"空钩也算收获吗", "Does air count?"});
            if (recoil || done) return {"钓到一条回声", "Caught an echo!"};
            if (hit) return {"哎，鱼在钓我", "It's catching me!"};
            return z == 1 ? Text {"鱼线甩到左边", "Casting left!"}
                 : z == 2 ? Text {"右边有水花", "Splash on the right!"}
                          : Text {"往池子中间抛", "Cast to the middle"};

        case Play::cable:
            if (cue && ! cue->anchored) return {"没线头，先收线", "Reeling it in"};
            if (s >= 3)
            {
                if (done) return {"接好啦，别打结", "Patched! No knots!"};
                if (s == 5) return {"修修这排小插孔", "Fix the pin row!"};
                return s == 4 ? Text {"两块颜色接起来", "Patch both colours"} : Text {"补上断开的线", "Mend the loose end"};
            }
            if (s == 2) return beat ({"夹稳这根柱子", "Clamp the post!"}, {"拔出来一点啦", "It moved a bit!"});
            if (hit) return {"这根线力气好大", "The cable pulls!"};
            return cue && cue->bias < 0.f ? Text {"拉拉左路的线", "Tug the left lead!"}
                                         : Text {"收紧右路的线", "Tug the right lead!"};

        case Play::keys:
            if (z == 1) return beat ({"踩一下会响吗", "Step for a note?"}, {"脚下蹦出个音", "A note popped out!"});
            if (z == 2) return beat ({"给纸带打个孔", "Punch the roll!"}, {"一排洞洞会唱歌", "The holes can sing!"});
            if (z == 3) return beat ({"摇摇五度圈", "Crank the fifths!"}, {"音盒转起来啦", "My music box spins!"});
            if (! cue || ! cue->pattern[0]) return {"音叉，听清了吗", "Hear that, fork?"};
            if (cue->bias < -.11f) return {"音有点低，抬一点", "A bit flat. Up!"};
            if (cue->bias > .11f) return {"音有点高，降一点", "A bit sharp. Down!"};
            return {"音叉对准啦", "Right on pitch!"};

        case Play::metronome:
            if (z == 2 || s == 2)
            {
                if (! cue || cue->pattern[0] == 0) return {"敲哪口钟好呢", "Which bell first?"};
                if (cue->pattern[1]) return pair ({"小调钟，轻点敲", "Soft minor bells"}, {"叮，有点想家", "Ding! Homesick..."});
                return pair ({"大调钟，亮晶晶", "Bright major bells"}, {"叮，太阳出来啦", "Ding! Hello, sun!"});
            }
            return pair ({"跟钟摆，左、右", "Tick, tock, sway!"}, {"我来给钟摆数拍", "Keeping bell time!"});

        case Play::record:
            if (z == 1) return beat ({"铅笔帮我绕带", "Pencil, rewind!"}, {"卡带别咬笔呀", "Don't eat my pen!"});
            if (z == 2) return beat ({"排练，准备打板", "Rehearsal! Slate!"}, {"咔，先试一条", "Clap! Dry run!"});
            if (z == 12) return {"卷起红色引带", "Roll the red leader"};
            if (s == 1) return {"嘘，我在数秒", "Shh, counting..."};
            if (s == 2) return {"守着带子别打结", "No tape tangles!"};
            if (s == 3) return {"两根针在跳舞", "Dancing needles!"};
            return {"声音画成一长条", "A strip of sound!"};

        case Play::fan:
            switch (v)
            {
                case 0: case 2:
                    if (cue && cue->value <= .38f) return {"小风扇，吹吹凉", "A gentle breeze"};
                    if (hit) return {"救命，我要飞啦", "I'm blowing away!"};
                    return v == 2 ? Text {"两台风扇一起转", "Twin fans on!"} : Text {"呼，给芯片吹风", "Cool that chip!"};
                case 1: case 3:
                    if (recoil) return {"冰块变水啦", "My ice melted!"};
                    return v == 1 ? Text {"给芯片敷冰袋", "Ice for the chip!"} : Text {"显卡也要冰敷", "Ice for the GPU!"};
                case 4: return beat ({"给内存腾个窝", "Make room for RAM"}, {"这摞内存好沉", "Heavy RAM stack!"});
                case 5: return beat ({"接住显存小方块", "Catch the VRAM!"}, {"显存压扁我啦", "Squished by VRAM!"});
                case 6: return beat ({"硬盘转慢点呀", "Slow down, disk!"}, {"磁头别挠痒痒", "That tickles!"});
                case 7: return beat ({"等个数据包", "Packet incoming!"}, {"接住下载包啦", "Delivery caught!"});
                case 8: return beat ({"包裹送出去啦", "Off it goes!"}, {"上行包，准备发", "Upload parcel!"});
                case 9: return cue && cue->bias > .5f ? Text {"电池开饭啦", "Battery snack!"} : Text {"省点电，慢慢用", "Easy on the juice!"};
                default: return {"探头，听得见吗", "Sensor, you there?"};
            }

        case Play::gadget:
            switch (v)
            {
                case 0: return beat ({"我来算算库存", "Count the stock!"}, {"加号也来帮忙", "Plus to the rescue!"});
                case 1:
                    if (cue && cue->pattern[1] == 1) return {"红绿蓝，各一滴", "Red, green, blue!"};
                    if (cue && cue->pattern[1] == 2) return {"调一滴亮亮的", "Mix a bright drop!"};
                    return {"滴管别喷我呀", "No splashes!"};
                case 2: return beat ({"试试这块秒表", "Test the stopwatch!"}, {"快跑，冲过纸带", "Race the ribbon!"});
                case 3: return beat ({"试个倒计时", "Timer test!"}, {"铃铛比我先跳", "Bells jump first!"});
                case 4: return {"拿尺量量我多高", "How tall am I?"};
                case 5: return cue && cue->pattern[1] ? Text {"布谷鸟到点啦", "Cuckoo's up!"} : Text {"钟面又翻一页", "Another page!"};
                case 6: return beat ({"便签折个角", "Fold the corner"}, {"试飞小纸机", "Paper plane test!"});
                default: return {};
            }

        case Play::tape:
            if (s == 1) return pair ({"点歌台压扁啦", "Tiny song booth!"}, {"小窗也能点歌", "Tiny window DJ!"});
            if (z == 2)
                return cue && cue->pattern[2] ? Text {"给这格推子拧拧紧", "Tighten one slider!"}
                                              : Text {"前级推子松了吗", "Loose preamp knob?"};
            if (z == 3)
            {
                if (cue && cue->bias < 0.f) return {"空歌单，等你点歌", "Your request?"};
                return beat ({"谁点的这首歌", "Who chose this one?"}, {"歌票塞进盒里", "Ticket in the box!"});
            }
            if (z == 4) return {"把封面裱起来", "Frame the cover!"};
            if (v == 2) return pair ({"暂停，我也歇会儿", "Paused. Me too!"}, {"替你守住这首", "Saving your spot!"});
            if (v == 0) return pair ({"线插好，等你点歌", "Plug ready! Song?"}, {"想听哪一首呀", "What shall we play?"});
            return pair ({"接好线，开唱啦", "Plug in the music!"}, {"插头也跟着跳", "My plug is dancing!"});

        case Play::stamp:
            if (z == 2) return pair ({"歌名借我唱一句", "Sing the title!"}, {"麦克风到我啦", "My turn at the mic!"});
            if (z == 3) return hit ? Text {"咔嚓，明星照", "Snap! Star photo!"} : Text {"看镜头，笑一个", "Camera! Smile!"};
            if (z == 4) return {"给主唱打个拍", "Cue the singer!"};
            if (z == 5) return {"找准调再开唱", "Find the key!"};
            if (done) return s == 5 ? Text {"带子收好啦", "Tape tucked away!"} : Text {"唱片归套啦", "Back in the sleeve!"};
            switch (s)
            {
                case 1: return {"让我搓两下黑胶", "Scratch that vinyl!"};
                case 2: return {"小光碟闪我眼啦", "Shiny little CD!"};
                case 3: return {"屏幕里掉出唱片", "A disc from the TV!"};
                case 4: return {"拍立得也来签名", "Sign my photo!"};
                case 5: return {"透明带子转呀转", "See the tape spin?"};
                default: return {"从封套抽张唱片", "Out of the sleeve!"};
            }

        case Play::orbit:
            switch (v)
            {
                case 1: return beat ({"飞碟在哪一圈", "Which ring, UFO?"}, {"雷达逮到你啦", "Radar found you!"});
                case 2:
                    if (done) return {"星星拼图拼好啦", "Star puzzle done!"};
                    if (cue && cue->pattern[1] == 2) return {"把星星串成圈", "A ring of stars!"};
                    if (cue && cue->pattern[1] == 3) return {"三颗拼个三角", "Join three stars!"};
                    return {"星星拼个小方框", "A square of stars!"};
                case 3: return beat ({"星星琴有两根弦", "Two cosmic strings"}, {"拨一下，叮咚", "Pluck! Ding dong!"});
                case 4:
                    if (! done) return {"给星星花浇点水", "Water the star!"};
                    if (cue && cue->pattern[0] == 2) return {"开了七片花瓣", "Seven petals!"};
                    if (cue && cue->pattern[0] == 1) return {"开了五片花瓣", "Five petals!"};
                    return {"三瓣小花开啦", "Three petals!"};
                case 5: return beat ({"风车带我钻星洞", "Star tunnel ride!"}, {"风车慢点，晕啦", "Slow down, wheel!"});
                case 6: return beat ({"我要吸一团星云", "Catch a nebula!"}, {"磁铁粘满星星", "Magnet full of stars!"});
                case 7: return pair ({"转一转万花筒", "Turn the star scope"}, {"数不清几颗星啦", "Too many stars!"});
                default: return beat ({"小卫星，出发", "Satellite, go!"}, {"又绕回来找我啦", "Back in orbit!"});
            }
        case Play::chrome:
            switch (m.propFrame)
            {
                case 1: return {"脚底怎么黏黏的", "My feet are sticky!"};
                case 2: return {"拔不出来啦", "I'm stuck in chrome!"};
                case 4: return {"糟了，到下巴啦", "Up to my chin!"};
                case 5: case 6: return pair ({"扭呀扭，快松开", "Wiggle me loose!"}, {"我可不要镀铬呀", "No chrome coat!"});
                case 7: return {"啵，弹出来啦", "Pop! I'm out!"};
                default: return {"呼，差点成雕像", "Almost a statue!"};
            }
        case Play::prism:
            if (done) return {"猜猜哪个是真的", "Which one's me?"};
            if (recoil) return {"咦，你也长这样", "You look like me!"};
            switch (s)
            {
                case 1: return {"时间到，变俩我", "Timer twins!"};
                case 2: return {"拍子一到就分身", "Twins on the beat!"};
                case 3: return {"每逢第一拍变身", "Downbeat twins!"};
                case 4: return {"咚一声，多俩我", "Kick drum twins!"};
                case 5: return {"换歌就换分身", "New track, new twins!"};
                default: return pair ({"变个我陪你玩", "A twin for you!"}, {"快看我的分身术", "Watch me double!"});
            }
        default: return {};
    }
}
} // namespace stories

inline PetStory petStory (int room, const RoomMotion& m, int turn, bool chinese,
                          const RoomCue* cue = nullptr) noexcept
{
    if (room == 1 || m.play == Play::traffic) return {};
    if (room == 0) return {chinese ? "捕星营地" : "Star Camp", stories::stars (m, turn).in (chinese)};
    if (room == 2) return {chinese ? "架子鼓房" : "Drum Room", stories::speakers (m, turn).in (chinese)};

    const auto set = stories::theme (m.play);
    stories::Text line {};
    if (m.live && m.propFrame > 0)
        line = stories::act (m, turn, cue && cue->play == m.play ? cue : nullptr);
    else if (! m.live && m.propFrame == 1)
        line = set.quiet;
    return {set.name.in (chinese), line.in (chinese)};
}
} // namespace y2k::petjam
