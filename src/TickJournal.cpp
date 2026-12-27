#include "TickJournal.h"

GameState::Values& DeclaredValues(GameState& state, world::Lifetime lifetime)
{
    switch (lifetime)
    {
    case world::Lifetime::SAVED:
        return state.values;
    case world::Lifetime::SESSION:
        return state.transient.values;
    case world::Lifetime::ROOM:
        break;
    }
    return state.transient.room_values;
}

const GameState::Values& DeclaredValues(const GameState& state, world::Lifetime lifetime)
{
    return DeclaredValues(const_cast<GameState&>(state), lifetime);
}

bool TickJournal::Journaled(Entry::Kind kind, const void* object, std::size_t index, std::string_view key)
{
    return !journaled.emplace(kind, object, index, std::string(key)).second;
}

void TickJournal::Body(const SpriteList& bodies, std::size_t index)
{
    if (Journaled(Entry::Kind::BODY, &bodies, index))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::BODY;
    entry.index = index;
    entry.body = bodies.at(index);
    entries.push_back(std::move(entry));
}

void TickJournal::Flag(FlagSet& flags, uint16_t id)
{
    if (Journaled(Entry::Kind::FLAG, &flags, id))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::FLAG;
    entry.flags = &flags;
    entry.flag = id;
    entry.was_set = flags.IsSet(id);
    entries.push_back(std::move(entry));
}

void TickJournal::Value(GameState& state, world::Lifetime lifetime, std::string_view key)
{
    if (Journaled(Entry::Kind::VALUE, &state, static_cast<std::size_t>(lifetime), key))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::VALUE;
    entry.state = &state;
    entry.lifetime = lifetime;
    entry.key = key;
    const GameState::Values& values = DeclaredValues(state, lifetime);
    if (const auto found = values.find(key); found != values.end())
    {
        entry.value = found->second;
    }
    entries.push_back(std::move(entry));
}

void TickJournal::Story(GameState& state)
{
    if (Journaled(Entry::Kind::STORY, &state, 0))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::STORY;
    entry.state = &state;
    // The copy without the declared values (journaled by Value, and perhaps large)
    GameState::Values values = std::move(state.values);
    GameState::Values session = std::move(state.transient.values);
    GameState::Values room = std::move(state.transient.room_values);
    entry.story.emplace(state);
    state.values = std::move(values);
    state.transient.values = std::move(session);
    state.transient.room_values = std::move(room);
    entries.push_back(std::move(entry));
}

void TickJournal::Combat(GameState& state)
{
    if (Journaled(Entry::Kind::COMBAT, &state, 0))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::COMBAT;
    entry.state = &state;
    entry.combat = state.transient.combat;
    entries.push_back(std::move(entry));
}

void TickJournal::Friday(GameState& state)
{
    if (Journaled(Entry::Kind::FRIDAY, &state, 0))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::FRIDAY;
    entry.state = &state;
    entry.friday = state.transient.friday;
    entries.push_back(std::move(entry));
}

void TickJournal::Byte(uint8_t& target)
{
    if (Journaled(Entry::Kind::BYTE, &target, 0))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::BYTE;
    entry.byte = &target;
    entry.flag = target;
    entries.push_back(std::move(entry));
}

void TickJournal::Bool(bool& target)
{
    if (Journaled(Entry::Kind::BOOL, &target, 0))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::BOOL;
    entry.flag_bool = &target;
    entry.was_set = target;
    entries.push_back(std::move(entry));
}

void TickJournal::Playback(ControllerPlayback& playback)
{
    if (Journaled(Entry::Kind::PLAYBACK, &playback, 0))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::PLAYBACK;
    entry.playback = &playback;
    entry.playback_was = playback.Snapshot();
    entries.push_back(std::move(entry));
}

void TickJournal::U16(uint16_t& target)
{
    if (Journaled(Entry::Kind::U16, &target, 0))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::U16;
    entry.word = &target;
    entry.word_was = target;
    entries.push_back(std::move(entry));
}

void TickJournal::Undo(const void* key, std::function<void()> undo)
{
    if (Journaled(Entry::Kind::UNDO, key, 0))
    {
        return;
    }
    Entry entry;
    entry.kind = Entry::Kind::UNDO;
    entry.undo = std::move(undo);
    entries.push_back(std::move(entry));
}

void TickJournal::RollBack(const Mark& mark, SpriteList& bodies, std::vector<uint8_t>& sounds, GameRandom& random)
{
    // The entries since mark go: a write after this needs its own
    journaled.clear();
    while (entries.size() > mark.entries)
    {
        Entry& entry = entries.back();
        switch (entry.kind)
        {
        case Entry::Kind::BODY:
            bodies.at(entry.index) = entry.body;
            break;
        case Entry::Kind::FLAG:
            entry.flags->Set(entry.flag, entry.was_set);
            break;
        case Entry::Kind::VALUE:
        {
            GameState::Values& values = DeclaredValues(*entry.state, entry.lifetime);
            if (entry.value)
            {
                values.insert_or_assign(entry.key, *entry.value);
            }
            else
            {
                values.erase(entry.key);
            }
            break;
        }
        case Entry::Kind::STORY:
        {
            GameState& state = *entry.state;
            GameState::Values values = std::move(state.values);
            GameState::Values session = std::move(state.transient.values);
            GameState::Values room = std::move(state.transient.room_values);
            state = std::move(*entry.story);
            state.values = std::move(values);
            state.transient.values = std::move(session);
            state.transient.room_values = std::move(room);
            break;
        }
        case Entry::Kind::COMBAT:
            entry.state->transient.combat = entry.combat;
            break;
        case Entry::Kind::FRIDAY:
            entry.state->transient.friday = entry.friday;
            break;
        case Entry::Kind::BYTE:
            *entry.byte = static_cast<uint8_t>(entry.flag);
            break;
        case Entry::Kind::BOOL:
            *entry.flag_bool = entry.was_set;
            break;
        case Entry::Kind::PLAYBACK:
            entry.playback->Restore(entry.playback_was);
            break;
        case Entry::Kind::U16:
            *entry.word = entry.word_was;
            break;
        case Entry::Kind::UNDO:
            entry.undo();
            break;
        }
        entries.pop_back();
    }
    if (sounds.size() > mark.sounds)
    {
        sounds.resize(mark.sounds);
    }
    random = mark.random;
}
