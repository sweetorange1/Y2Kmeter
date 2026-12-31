#pragma once
#include <juce_core/juce_core.h>

namespace y2k::petjam
{
inline constexpr int outfitCount = 6;
inline int priceOf (int id)
{
    constexpr int prices[] { 0, 8, 25, 12, 16, 36 };
    return juce::isPositiveAndBelow (id, outfitCount) ? prices[id] : -1;
}
inline juce::String outfitName (int id)
{
    constexpr const char* names[] { "原装", "霓虹耳机", "像素皇冠", "星星发夹", "蝴蝶结", "太空天线" };
    return juce::isPositiveAndBelow (id, outfitCount) ? juce::String::fromUTF8 (names[id]) : juce::String();
}

// Local preview economy. Calls run on the message thread. A purchase commits
// the debit, ownership and worn item as a single replacement of the save file.
class PetWallet
{
public:
    enum class Result { bought, equipped, unchanged, shortfall, failed };

    explicit PetWallet (juce::File save) : file (std::move (save))
    {
        const auto data = juce::JSON::parse (file);
        state.coins = juce::jlimit (0, limit, (int) data.getProperty ("coins", 0));
        state.owned = 1 | ((int) data.getProperty ("owned", 1) & ((1 << outfitCount) - 1));
        state.visits = (int) data.getProperty ("visits", 0) & 7;
        state.seconds = juce::jlimit (0, 59, (int) data.getProperty ("roomSeconds", 0));
        const int id = (int) data.getProperty ("equipped", 0);
        if (juce::isPositiveAndBelow (id, outfitCount) && (state.owned & (1 << id))) state.equipped = id;
    }
    int coins() const { return state.coins; }
    int owned() const { return state.owned; }
    int equipped() const { return state.equipped; }
    int seconds() const { return state.seconds; }

    Result wear (int id, int currentOutfit = -1)
    {
        if (! juce::isPositiveAndBelow (id, outfitCount)) return Result::failed;
        if (id == (currentOutfit < 0 ? state.equipped : currentOutfit)) return Result::unchanged;
        auto next = state;
        const int cost = (next.owned & (1 << id)) ? 0 : priceOf (id);
        if (cost > next.coins) return Result::shortfall;
        next.coins -= cost;
        next.owned |= 1 << id;
        next.equipped = id;
        if (! commit (next)) return Result::failed;
        return cost ? Result::bought : Result::equipped;
    }

    bool saveSeconds (int seconds)
    {
        auto next = state;
        next.seconds = juce::jlimit (0, 59, seconds);
        return next.seconds == state.seconds || commit (next);
    }
    // The host tracks active time. Reset saved progress and award the coin
    // in the same transaction so reopening cannot repeat a completed minute.
    int roomMinute()
    {
        auto next = state;
        next.seconds = 0;
        return credit (next, 1);
    }
    int pinballReward (int score)
    {
        if (score <= 0) return 0;
        return credit (state, 2 + juce::jmin (8, score / 2500));
    }
    int visit (int room)
    {
        if (! juce::isPositiveAndBelow (room, 3) || (state.visits & (1 << room))) return 0;
        auto next = state;
        next.visits |= 1 << room;
        return credit (next, 3);
    }

private:
    static constexpr int limit = 999999;
    struct State { int coins = 0, owned = 1, equipped = 0, visits = 0, seconds = 0; };
    juce::File file;
    State state;
    int credit (State next, int amount)
    {
        const int added = juce::jmin (limit - next.coins, amount);
        next.coins += added;
        return commit (next) ? added : -1;
    }
    bool commit (State next)
    {
        if (file.getParentDirectory().createDirectory().failed()) return false;
        juce::DynamicObject::Ptr obj = new juce::DynamicObject();
        obj->setProperty ("coins", next.coins);
        obj->setProperty ("owned", next.owned);
        obj->setProperty ("equipped", next.equipped);
        obj->setProperty ("visits", next.visits);
        obj->setProperty ("roomSeconds", next.seconds);
        juce::TemporaryFile tmp (file);
        if (! tmp.getFile().replaceWithText (juce::JSON::toString (juce::var (obj.get())))
            || ! tmp.overwriteTargetFileWithTemporary()) return false;
        state = next;
        return true;
    }
};
}
