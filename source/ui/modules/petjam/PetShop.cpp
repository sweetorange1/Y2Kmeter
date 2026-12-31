#if defined(Y2K_PETJAM_INTEGRATED)
#include "PetShop.h"
#include "PetWallet.h"
#include "../../PinkXPStyle.h"

namespace y2k::petjam
{
using namespace juce;

namespace
{
using Box = Rectangle<int>;
const Colour ink (0xff160c26), night (0xff23143e), shade (0xff392354), violet (0xff644294),
             lilac (0xffceb5ff), paper (0xfffff3fd), pink (0xffff85c6), aqua (0xff75f5eb),
             yellow (0xfff4fc87), trim (0xff692249), gold (0xffffad35), berry (0xffd2378c);
const Box mirror (12, 42, 184, 206), buyButton (232, 267, 200, 38), closeButton (528, 5, 26, 23);
Box slot (int i) { return {206 + (i % 2) * 176, 42 + (i / 2) * 72, 166, 62}; }
String zh (const char* s) { return String::fromUTF8 (s); }

void fill (Graphics& g, Box b, Colour c)
{
    g.setColour (c);
    g.fillRect (b);
}
void label (Graphics& g, const String& text, Box b, Colour c, int height, int align = Justification::centred)
{
    const auto font = PinkXP::getFont (11.0f).withHeight (static_cast<float> (height));
    g.setColour (c);
    g.setFont (font);
    g.drawFittedText (text, b.translated (0, roundToInt (PinkXP::opticalNudge (font))), align, 1, .8f);
}
void sparkle (Graphics& g, int x, int y, int r, Colour c)
{
    fill (g, {x - r, y - 1, 2 * r, 2}, c);
    fill (g, {x - 1, y - r, 2, 2 * r}, c);
    if (r > 4) fill (g, {x - 2, y - 2, 4, 4}, c);
}
void coin (Graphics& g, int x, int y)
{
    fill (g, {x - 5, y - 8, 10, 16}, gold);
    fill (g, {x - 7, y - 6, 14, 12}, gold);
    fill (g, {x - 4, y - 7, 8, 12}, yellow);
    fill (g, {x - 6, y - 5, 12, 9}, yellow);
    fill (g, {x - 4, y - 5, 3, 3}, paper);
    fill (g, {x - 1, y - 4, 3, 8}, trim);
}

// Shelf pictograms stay legible at 2x, independently of the animated fitting room.
void icon (Graphics& g, int id, int cx, int cy)
{
    auto stamp = [&] (std::initializer_list<const char*> rows, int scale = 2)
    {
        int y = cy - int (rows.size()) * scale / 2;
        for (auto* row : rows)
        {
            int x = cx - int (std::char_traits<char>::length (row)) * scale / 2;
            for (; *row; ++row, x += scale)
            {
                const Colour* c = nullptr;
                switch (*row)
                {
                    case '#': c = &ink; break;
                    case 'W': c = &paper; break;
                    case 'P': c = &pink; break;
                    case 'R': c = &berry; break;
                    case 'Y': c = &yellow; break;
                    case 'A': c = &gold; break;
                    case 'C': c = &aqua; break;
                    case 'L': c = &lilac; break;
                    case 'V': c = &violet; break;
                    default: continue;
                }
                fill (g, {x, y, scale, scale}, *c);
            }
            y += scale;
        }
    };
    switch (id)
    {
        case 0:
            stamp ({ "......#####......", ".....#WWWWC#.....", ".....#W###C#.....",
                     "......#.#C#......", ".......#C#.......", ".....##WC##......",
                     "...##WW###CC##...", ".##WW##...##CC##.", "#WW##.......##CC#",
                     "#WCCCCCCCCCCCCCC#", ".###############." });
            break;
        case 1:
            stamp ({ ".....#######.....", "...##WWCCCCC##...", "..#CC#######CC#..",
                     ".#CC#.......#CC#.", ".#C#.........#C#.", ".#C#.........#C#.",
                     ".####.......####.", "#PPPV#.....#VPPP#", "#PWPV#.....#VPWP#",
                     "#PCPV#.....#VPCP#", "#PCPV#.....#VPCP#", "#PPPV#.....#VPPP#",
                     ".#VV#.......#VV#.", "..##.........##.." });
            break;
        case 2:
            stamp ({ ".......###.......", ".##...#WYY#...##.", "#WY#..#YYY#..#WY#",
                     "#YY#.#YAYA#.#YYY#", ".#YY#YYYYYY#YYY#.", ".#YYYYYPPYYYYYY#.",
                     "..#YAYPRRPYAYA#..", "..#AYYYPPYYYYA#..", "..#AAAAAAAAAAA#..",
                     "..#WYYYYYYYYYA#..", "..#############.." });
            break;
        case 3:
            stamp ({ "....#.......", "...#Y#......", "...#Y#......", "###YWY###...",
                     "#YWYYYYY#...", ".#YYYYA#....", "..#YYA#P#...", ".#YA#YA#P#..",
                     ".##..###RP#.", ".......#PR#.", "........##.." }, 3);
            break;
        case 4:
            stamp ({ ".####.......####.", "#WWPP##...##PPPP#", "#WPPPPP###PPPPPP#",
                     "#PPPRR#WPW#RRPPP#", "#PPRRP#PPP#PRRPP#", "#PPPPP#PRR#PPPPP#",
                     "#PPPRR#####RRPPP#", ".####PR#.#RP####.", "...#PPR#.#RPP#...",
                     "..#PPR#...#RPP#..", "..####.....####.." });
            break;
        case 5:
            stamp ({ ".....####.....", "....#WPPR#....", "....#PPPR#....", ".....####.....",
                     "......#C#.....", ".....#C#......", "......#C#.....", ".....#C#......",
                     "....######....", "...#WWCCCL#...", "..#CCCVVCCC#..", ".#VVVVVVVVVV#.",
                     ".############." }, 3);
            break;
    }
}
}

PetShop::PetShop()
{
    static_assert (itemCount == outfitCount, "Update the fitting room shelf with the wallet");
    setName ("Y2K Meter - Pet Shop");
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);
    setSize (sceneWidth, sceneHeight);
    startTimerHz (6);
}

void PetShop::refresh (int coins, int mask, int equipped, int activeSeconds)
{
    const int next = jlimit (0, itemCount - 1, equipped);
    const int nextOwned = mask | 1 | (1 << next);
    const int progress = jlimit (0, 59, activeSeconds);
    const bool changed = ! ready || balance != coins || owned != nextOwned || wearing != next;
    if (! changed && roomSeconds == progress) return;
    if (! ready || selected == wearing) selected = next;
    ready = true;
    balance = jmax (0, coins);
    owned = nextOwned;
    wearing = next;
    roomSeconds = progress;
    if (changed) pressed = none;
    repaint();
}

void PetShop::say (const String& text)
{
    message = text;
    messageUntil = Time::getMillisecondCounterHiRes() + 2800.0;
    repaint();
}

void PetShop::timerCallback()
{
    if (message.isNotEmpty() && Time::getMillisecondCounterHiRes() >= messageUntil)
    {
        message.clear();
        repaint();
    }
    if (! isShowing()) return;
    tick = (tick + 1) % 24;
    if (getWidth() == sceneWidth && getHeight() == sceneHeight) repaint (mirror);
    else repaint();
}

bool PetShop::canConfirm() const
{
    return ready && selected != wearing && (has (selected) || balance >= priceOf (selected));
}

void PetShop::userTriedToCloseWindow()
{
    if (auto close = onClose) close();
}

void PetShop::fire (int id)
{
    if (id >= firstItem && id < itemCount)
    {
        selected = id;
        message.clear();
        pressed = none;
        repaint();
    }
    else if (id == closeShop) userTriedToCloseWindow();
    else if (id == confirm && canConfirm())
    {
        if (auto buy = onBuyOrEquip) buy (selected);
    }
}

bool PetShop::keyPressed (const KeyPress& key)
{
    const auto k = key.getKeyCode();
    if (k == KeyPress::escapeKey || (key.getModifiers().isAltDown() && k == KeyPress::F4Key))
    {
        userTriedToCloseWindow();
        return true;
    }
    if (key.getModifiers().isAnyModifierKeyDown()) return false;
    if (k == KeyPress::leftKey)       fire ((selected + itemCount - 1) % itemCount);
    else if (k == KeyPress::rightKey) fire ((selected + 1) % itemCount);
    else if (k == KeyPress::upKey)    fire ((selected + itemCount - 2) % itemCount);
    else if (k == KeyPress::downKey)  fire ((selected + 2) % itemCount);
    else if (k >= '1' && k <= '6')    fire (k - '1');
    else if (k == KeyPress::returnKey || k == KeyPress::spaceKey) fire (confirm);
    else return false;
    return true;
}

int PetShop::hit (Point<int> p) const
{
    const Point<int> pt (p.x * sceneWidth / jmax (1, getWidth()), p.y * sceneHeight / jmax (1, getHeight()));
    if (closeButton.contains (pt)) return closeShop;
    if (buyButton.contains (pt) && canConfirm()) return confirm;
    for (int i = 0; i < itemCount; ++i)
        if (slot (i).contains (pt)) return i;
    return none;
}

void PetShop::mouseMove (const MouseEvent& e)
{
    const int next = hit (e.getPosition());
    if (next == hot) return;
    hot = next;
    setMouseCursor (hot == none ? MouseCursor::NormalCursor : MouseCursor::PointingHandCursor);
    repaint();
}
void PetShop::mouseDrag (const MouseEvent& e) { mouseMove (e); }
void PetShop::mouseExit (const MouseEvent&) { hot = none; repaint(); }
void PetShop::mouseDown (const MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown()) return;
    if (isShowing()) grabKeyboardFocus();
    mouseMove (e);
    pressed = hot;
    repaint();
}
void PetShop::mouseUp (const MouseEvent& e)
{
    const int target = pressed;
    pressed = none;
    repaint();
    if (target != none && hit (e.getPosition()) == target) fire (target);
}

void PetShop::drawMirror (Graphics& g)
{
    Graphics::ScopedSaveState scoped (g);
    g.reduceClipRegion (mirror);
    fill (g, mirror, lilac);
    fill (g, mirror.reduced (2), ink);
    fill (g, {18, 60, 172, 162}, violet);
    fill (g, {32, 62, 144, 150}, shade);
    fill (g, {38, 66, 132, 142}, night);

    // Striped shop awning, marquee bulbs and a two-tier fitting platform.
    for (int i = 0; i < 10; ++i)
    {
        const int x = 14 + 18 * i;
        fill (g, {x, 44, 18, 20}, ink);
        fill (g, {x, 44, 18, 15}, i % 2 ? paper : pink);
        fill (g, {x + 2, 59, 14, 3}, i % 2 ? lilac : berry);
        fill (g, {x + 3, 46, 12, 2}, i % 2 ? paper : Colour (0xffffc4e9));
    }
    for (int i = 0; i < 7; ++i)
        for (int x : {22, 180})
        {
            const int y = 71 + i * 16;
            fill (g, {x - 1, y - 1, 8, 8}, shade);
            fill (g, {x, y, 6, 6}, (i + tick / 3) % 4 ? lilac : yellow);
            fill (g, {x, y, 2, 2}, paper);
        }
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 11; ++col)
            fill (g, {16 + col * 16, 185 + row * 9, 16, 9}, (row + col) % 2 ? violet : shade);
    fill (g, {37, petY + 1, 134, 18}, ink);
    fill (g, {34, petY - 2, 140, 6}, aqua);
    fill (g, {36, petY - 2, 136, 2}, paper);
    fill (g, {40, petY + 4, 128, 10}, violet);
    for (int i = 0; i < 10; ++i)
        fill (g, {46 + i * 12, petY + 7, 8, 4}, (i + tick / 2) % 5 == 0 ? yellow : pink);

    sparkle (g, 52, 91,  4 + (tick % 4), pink);
    sparkle (g, 44, 146, 3 + (tick % 3), paper);
    sparkle (g, 156, 113, 7 - (tick % 4), aqua);
    sparkle (g, 147, 80, 3, paper);
    sparkle (g, 163, 159, 4, yellow);
    if (paintPet)
    {
        Graphics::ScopedSaveState clip (g);
        const Box stage (petX - 60, petY - 120, 120, 120);
        g.reduceClipRegion (stage);
        g.setImageResamplingQuality (Graphics::lowResamplingQuality);
        paintPet (g, stage, selected);
    }
    const bool current = selected == wearing;
    fill (g, {16, 222, 176, 22}, current ? aqua : yellow);
    label (g, zh (current ? "穿戴中  " : "试穿  ") + outfitName (selected),
           {18, 222, 172, 22}, ink, 16);
}

void PetShop::drawItem (Graphics& g, int id)
{
    const bool active = id == selected, over = id == hot;
    auto b = slot (id);
    if (pressed == id && over) b.translate (1, 1);
    fill (g, b.translated (2, 3), ink);
    fill (g, b, active ? yellow : over ? aqua : violet);
    fill (g, b.reduced (2), active ? ink : over ? violet : shade);
    if (active) fill (g, b.reduced (4), yellow);
    const int x = b.getX(), y = b.getY();
    fill (g, {x + 7, y + 7, 48, 48}, ink);
    fill (g, {x + 9, y + 9, 44, 44}, active ? paper : lilac);
    icon (g, id, x + 31, y + 31);
    label (g, outfitName (id), {x + 63, y + 7, 97, 24}, active ? ink : paper, 17, Justification::centredLeft);
    if (has (id))
    {
        const bool current = wearing == id;
        const Colour stamp = current ? aqua : lilac;
        fill (g, {x + 63, y + 32, 76, 21}, active ? night : ink);
        for (int i = 0; i < 3; ++i)
            fill (g, {x + 69 + 2 * i, y + 41 + 2 * i, 3, 3}, stamp);
        for (int i = 0; i < 5; ++i)
            fill (g, {x + 73 + 2 * i, y + 45 - 2 * i, 3, 3}, stamp);
        label (g, zh (current ? "穿戴中" : "已拥有"), {x + 84, y + 32, 53, 21}, stamp, 14);
    }
    else
    {
        coin (g, x + 71, y + 42);
        label (g, String (priceOf (id)) + zh (" 金币"), {x + 84, y + 31, 72, 22},
               active ? trim : yellow, 16, Justification::centredLeft);
    }
}

void PetShop::drawButton (Graphics& g, int id, const String& caption, Colour base)
{
    auto b = id == confirm ? buyButton : closeButton;
    const bool enabled = id != confirm || canConfirm();
    const bool down = enabled && hot == id && pressed == id;
    if (down) b.translate (1, 2);
    fill (g, b.translated (2, 2), ink);
    fill (g, b, ink);
    fill (g, b.reduced (2), ! enabled ? shade : hot == id ? paper : base);
    if (enabled)
    {
        fill (g, {b.getX() + 2, b.getY() + 2, b.getWidth() - 4, 2}, down ? violet : paper);
        fill (g, {b.getX() + 2, b.getBottom() - 4, b.getWidth() - 4, 2}, down ? paper : violet);
    }
    if (id == closeShop)
    {
        for (int i = -2; i <= 2; ++i)
            for (int sign : {-1, 1})
                fill (g, {b.getCentreX() - 1 + 2 * i, b.getCentreY() - 1 + 2 * i * sign, 3, 3}, ink);
    }
    else label (g, caption, b.reduced (5, 0), enabled ? ink : lilac, 18);
}

void PetShop::paint (Graphics& g)
{
    Graphics::ScopedSaveState restore (g);
    g.fillAll (ink);
    g.addTransform (AffineTransform::scale (getWidth() / float (sceneWidth), getHeight() / float (sceneHeight)));
    fill (g, {2, 2, 556, 332}, pink);
    fill (g, {3, 2, 554, 2}, paper);
    fill (g, {3, 30, 554, 2}, trim);
    fill (g, {4, 32, 552, 300}, night);

    // Shopping bag and balance in the title strip.
    fill (g, {16, 7, 11, 7}, ink);
    fill (g, {19, 9, 5, 5}, pink);
    fill (g, {11, 12, 21, 13}, ink);
    sparkle (g, 21, 18, 4, yellow);
    label (g, "PET SHOP", {39, 3, 94, 26}, ink, 18, Justification::centredLeft);
    fill (g, {136, 8, 2, 16}, trim);
    label (g, zh ("宠物商店"), {148, 3, 90, 26}, ink, 17, Justification::centredLeft);
    for (int y : {11, 16, 21}) fill (g, {233, y, 118, 2}, trim);
    fill (g, {362, 5, 158, 23}, ink);
    coin (g, 377, 16);
    label (g, zh ("金币"), {390, 5, 40, 23}, paper, 15, Justification::centredLeft);
    label (g, String (balance), {428, 5, 84, 23}, yellow, 19, Justification::centredRight);
    drawButton (g, closeShop, {}, paper);

    drawMirror (g);
    for (int row = 0; row < 3; ++row)
    {
        const int y = 105 + 72 * row;
        fill (g, {205, y, 345, 4}, ink);
        fill (g, {205, y, 345, 2}, violet);
    }
    for (int i = 0; i < itemCount; ++i) drawItem (g, i);

    fill (g, {4, 258, 552, 2}, violet);
    const bool current = selected == wearing, ownedItem = has (selected);
    const int cost = ownedItem ? 0 : priceOf (selected);
    const bool shortfall = cost > balance;
    const String status = shortfall ? zh ("还差 ") + String (cost - balance) + zh (" 金币")
                        : ! ownedItem ? zh ("花费 ") + String (cost) + zh (" 金币")
                        : current ? zh ("正在穿戴") : zh ("已拥有，免费换装");
    const String extra = ! ownedItem && ! shortfall ? zh ("兑换后剩余 ") + String (balance - cost) + zh (" 金币")
                       : zh ("每个房间首次拖入 +3");
    label (g, status, {12, 264, 210, 23}, shortfall ? pink : ownedItem ? aqua : yellow, 18);
    label (g, extra, {12, 287, 210, 19}, paper, 14);
    drawButton (g, confirm, zh (current ? "穿戴中" : ! ownedItem ? "兑换并穿戴"
                              : selected == 0 ? "换回原装" : "穿戴"), ownedItem ? aqua : yellow);
    label (g, zh ("听歌 ") + String (roomSeconds) + zh ("/60 秒"), {437, 264, 115, 21}, paper, 14);
    fill (g, {441, 288, 64, 12}, ink);
    fill (g, {443, 290, 60, 8}, violet);
    fill (g, {443, 290, roomSeconds, 8}, aqua);
    coin (g, 516, 294);
    label (g, "+1", {525, 284, 24, 20}, yellow, 16);
    label (g, message.isNotEmpty() ? message : zh ("方向键试穿   Enter 确认   Esc 关闭    |    房间听歌每分钟 +1，逛店暂停"),
           {11, 308, 538, 23}, message.isNotEmpty() ? yellow : lilac, 15);
}
}
#endif
