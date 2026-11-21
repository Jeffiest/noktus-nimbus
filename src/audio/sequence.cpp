#include "noktus/sequence.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace noktus::audio {

namespace {

// The loop markers' NRPNs.
constexpr int kLoopStart = 0;
constexpr int kLoopEnd = 1;
// Events played in one go at most: a loop with nothing in it would otherwise go round for ever.
constexpr int kMostEventsAtOnce = 1 << 16;

} // namespace

// What callers asked is held for the audio thread, which takes it as it steps; what it lets go of comes back here to be freed, never there.
void SequencePlayer::FreeRetired() {
    std::shared_ptr<const Bank>     bank;
    std::shared_ptr<const Sequence> sequence;
    {
        std::lock_guard lock(asked_mutex_);
        bank = std::move(retired_bank_);
        sequence = std::move(retired_sequence_);
    }
}

void SequencePlayer::SetBank(std::shared_ptr<const Bank> bank) {
    FreeRetired();
    std::lock_guard lock(asked_mutex_);
    asked_.bank = true;
    asked_.new_bank = std::move(bank);
}

void SequencePlayer::SetSequence(std::shared_ptr<const Sequence> sequence) {
    FreeRetired();
    std::lock_guard lock(asked_mutex_);
    asked_.sequence = true;
    asked_.new_sequence = std::move(sequence);
    asked_.play = false;
    playing_.store(false);
}

void SequencePlayer::Play() {
    std::lock_guard lock(asked_mutex_);
    asked_.play = true;
    asked_.stop = false;
}

void SequencePlayer::Stop() {
    std::lock_guard lock(asked_mutex_);
    asked_.stop = true;
    asked_.play = false;
    playing_.store(false);
}

void SequencePlayer::Rewind() {
    std::lock_guard lock(asked_mutex_);
    asked_.rewind = true;
}

void SequencePlayer::SetVolume(float volume) {
    std::lock_guard lock(asked_mutex_);
    asked_.volume = std::isfinite(volume) ? std::clamp(volume, 0.0f, 1.0f) : 0.0f;
}

void SequencePlayer::SetBus(Bus bus) {
    std::lock_guard lock(asked_mutex_);
    asked_.bus = bus;
}

void SequencePlayer::Message(std::uint8_t status, std::uint8_t data1, std::uint8_t data2) {
    std::lock_guard lock(asked_mutex_);
    if (asked_.message_count < kMostMessages) {
        asked_.messages[asked_.message_count++] = {status, data1, data2};
    }
}

// Called with asked_mutex_ held, on the audio thread: what it lets go of waits for the callers to free it. Where the last is still waiting, it
// stays in what's asked instead, freed by the callers when they next ask for one.
void SequencePlayer::Retire(std::shared_ptr<const Bank> &&bank, std::shared_ptr<const Sequence> &&sequence) {
    if (bank != nullptr) {
        if (retired_bank_ == nullptr) {
            retired_bank_ = std::move(bank);
        } else {
            asked_.new_bank = std::move(bank);
        }
    }
    if (sequence != nullptr) {
        if (retired_sequence_ == nullptr) {
            retired_sequence_ = std::move(sequence);
        } else {
            asked_.new_sequence = std::move(sequence);
        }
    }
}

// On the audio thread: what the callers asked, in the order a port would take it.
void SequencePlayer::Take(VoiceControl &voices) {
    std::lock_guard lock(asked_mutex_);
    if (asked_.bank) {
        asked_.bank = false;
        ForgetAll(voices); // their layers point into the bank
        std::shared_ptr<const Bank> old = std::exchange(bank_, std::move(asked_.new_bank));
        asked_.new_bank = nullptr;
        Retire(std::move(old), nullptr);
    }
    if (asked_.sequence) {
        asked_.sequence = false;
        ReleaseAll(voices);
        std::shared_ptr<const Sequence> old = std::exchange(sequence_, std::move(asked_.new_sequence));
        asked_.new_sequence = nullptr;
        Retire(nullptr, std::move(old));
        running_ = false;
        asked_.rewind = true;
    }
    if (asked_.rewind) {
        asked_.rewind = false;
        ReleaseAll(voices); // nothing of where it stood sounds on unfollowed
        at_ = 0;
        due_ = 0.0;
        fetched_ = false;
        tempo_ = 500000;
        loops_ = {};
        parameter_ = kNone;
        entry_ = kNone;
        channels_ = {};
        ticked_ = 0;
        ticks_.store(0);
    }
    if (asked_.stop) {
        asked_.stop = false;
        running_ = false;
        ReleaseAll(voices);
    }
    if (asked_.play) {
        asked_.play = false;
        running_ = sequence_ != nullptr && at_ < sequence_->events.size();
    }
    if (asked_.volume != volume_ || asked_.bus != bus_) {
        volume_ = asked_.volume;
        bus_ = asked_.bus;
        for (int channel = 0; channel < static_cast<int>(kChannels); channel++) {
            Update(voices, channel);
        }
    }
    for (std::size_t i = 0; i < asked_.message_count; i++) {
        ChannelMessage(voices, asked_.messages[i][0], asked_.messages[i][1], asked_.messages[i][2]);
    }
    asked_.message_count = 0;
    playing_.store(running_);
}

// The next event's time: its delta at the tempo as it stands now.
void SequencePlayer::Fetch(int rate) {
    const SequenceEvent &event = sequence_->events[at_];
    const double         frames_per_tick = static_cast<double>(tempo_) * 1e-6 * rate / std::max(sequence_->division, 1);
    due_ += event.delta * frames_per_tick;
    fetched_ = true;
}

std::size_t SequencePlayer::Step(VoiceControl &voices, std::size_t elapsed, std::size_t most) {
    // The frames since the last step passed as things stood then: before what's been asked since.
    if (running_ && fetched_) {
        due_ -= static_cast<double>(elapsed);
    }
    Take(voices);
    // Notes whose voices have all ended are forgotten.
    for (Note &note : notes_) {
        if (note.used && std::none_of(note.sounds.begin(), note.sounds.begin() + static_cast<std::ptrdiff_t>(note.count), [&](SoundId s) { return voices.Playing(s); })) {
            note = Note{};
        }
    }
    if (!running_) {
        return most;
    }
    if (!fetched_) {
        due_ = 0.0;
        Fetch(voices.Rate());
    }
    for (int budget = kMostEventsAtOnce; running_ && due_ <= 0.0; budget--) {
        if (budget == 0) {
            running_ = false; // a loop with nothing in it
            break;
        }
        const SequenceEvent &event = sequence_->events[at_++];
        ticked_ += event.delta;
        Dispatch(voices, event);
        if (!running_) {
            break;
        }
        if (at_ >= sequence_->events.size()) {
            running_ = false; // its end, unmarked
            break;
        }
        Fetch(voices.Rate());
    }
    ticks_.store(ticked_);
    playing_.store(running_);
    if (!running_) {
        return most;
    }
    return static_cast<std::size_t>(std::clamp(std::ceil(due_), 1.0, static_cast<double>(most)));
}

void SequencePlayer::Dispatch(VoiceControl &voices, const SequenceEvent &event) {
    switch (event.kind) {
        case SequenceEvent::Kind::Tempo:
            if (event.tempo != 0) {
                tempo_ = event.tempo;
            }
            return;
        case SequenceEvent::Kind::End:
            running_ = false;
            return;
        case SequenceEvent::Kind::Channel:
            // The loop markers are read as they pass, then go on to the channel as any controller does.
            if ((event.status & 0xF0) == 0xB0) {
                LoopMarker(event.data1, event.data2);
            }
            ChannelMessage(voices, event.status, event.data1, event.data2);
            return;
    }
}

void SequencePlayer::LoopMarker(int controller, int value) {
    switch (controller) {
        case 99:
            parameter_ = value;
            entry_ = kNone;
            return;
        case 100:
        case 101:
            // A registered parameter chosen: data entry no longer marks a loop. (Controller 98, the non-registered one's low half, leaves it: the
            // usual order is 99 then 98.)
            parameter_ = kNone;
            entry_ = kNone;
            return;
        case 6: {
            entry_ = value;
            if (parameter_ != kLoopStart) {
                return;
            }
            // Loop n opens just after this data entry: an open one of the same number, or a free place.
            Loop *loop = nullptr;
            for (Loop &candidate : loops_) {
                if (candidate.id == value) {
                    loop = &candidate;
                    break;
                }
            }
            for (Loop &candidate : loops_) {
                if (loop == nullptr && candidate.id == kNone) {
                    loop = &candidate;
                }
            }
            if (loop != nullptr) {
                *loop = {.id = value, .remaining = kNone, .resume = at_};
            }
            return;
        }
        case 38: {
            if (parameter_ != kLoopEnd || entry_ == kNone) {
                return;
            }
            Loop *loop = nullptr;
            for (Loop &candidate : loops_) {
                if (candidate.id == entry_) {
                    loop = &candidate;
                }
            }
            if (loop == nullptr) {
                return; // closed but never opened
            }
            // Its count read the first time round; 0 goes back for ever.
            if (loop->remaining == kNone) {
                loop->remaining = value;
            }
            if (value != 0 && loop->remaining == 0) {
                loop->remaining = kNone; // done: on past it, and counted afresh if met again
                return;
            }
            at_ = loop->resume;
            if (value != 0) {
                loop->remaining--;
            }
            return;
        }
        default:
            return;
    }
}

void SequencePlayer::ChannelMessage(VoiceControl &voices, std::uint8_t status, std::uint8_t data1, std::uint8_t data2) {
    const int channel = status & 0x0F;
    const int note = data1 & 0x7F;
    const int value = data2 & 0x7F;
    switch (status & 0xF0) {
        case 0x90:
            if (value != 0) {
                NoteOn(voices, channel, note, value);
                return;
            }
            NoteOff(voices, channel, note);
            return;
        case 0x80:
            NoteOff(voices, channel, note);
            return;
        case 0xB0:
            Controller(voices, channel, note, value);
            return;
        case 0xC0:
            channels_[channel].program = note;
            return;
        case 0xE0:
            channels_[channel].bend = note | value << 7;
            Update(voices, channel);
            return;
        default:
            return;
    }
}

void SequencePlayer::Controller(VoiceControl &voices, int channel, int controller, int value) {
    Channel &state = channels_[channel];
    switch (controller) {
        case 6:
            if (state.parameter == 0) {
                state.bend_range = value; // registered parameter 0, the bend's range in semitones
                Update(voices, channel);
            }
            return;
        case 7:
            state.volume = value;
            Update(voices, channel);
            return;
        case 10:
            state.pan = value;
            Update(voices, channel);
            return;
        case 11:
            state.expression = value;
            Update(voices, channel);
            return;
        case 64:
            state.sustain = value >= 64;
            if (!state.sustain) {
                for (Note &note : notes_) {
                    if (note.used && note.channel == channel && note.held) {
                        Release(voices, note);
                    }
                }
            }
            return;
        case 98:
        case 99:
            state.parameter = 0x3FFF; // a non-registered parameter: data entry no longer sets the registered one
            return;
        case 100:
            state.parameter = (state.parameter & 0x3F80) | value;
            return;
        case 101:
            state.parameter = (state.parameter & 0x7F) | value << 7;
            return;
        case 120: // all sound off
            for (Note &note : notes_) {
                if (note.used && note.channel == channel) {
                    for (std::size_t i = 0; i < note.count; i++) {
                        voices.Stop(note.sounds[i]);
                    }
                    note = Note{};
                }
            }
            return;
        case 121: // reset controllers, the sustain pedal lifted with them
            state.expression = 127;
            state.bend = 8192;
            state.sustain = false;
            state.parameter = 0x3FFF;
            for (Note &note : notes_) {
                if (note.used && note.channel == channel && note.held) {
                    Release(voices, note);
                }
            }
            Update(voices, channel);
            return;
        case 123: // all notes off
            for (Note &note : notes_) {
                if (note.used && note.channel == channel && !note.released) {
                    Release(voices, note);
                }
            }
            return;
        default:
            return;
    }
}

Key SequencePlayer::KeyFor(int channel, int note, int velocity) const {
    const Channel &state = channels_[channel];
    return Key{.bus = bus_,
               .program = state.program,
               .note = note,
               .velocity = velocity,
               .volume = static_cast<float>(state.volume) / 128.0f * static_cast<float>(state.expression) / 128.0f * volume_,
               .pan = state.pan,
               .bend = state.bend,
               .bend_range = state.bend_range * kFinePerSemitone};
}

void SequencePlayer::NoteOn(VoiceControl &voices, int channel, int note, int velocity) {
    // The same note on the same channel again lets the last one go first.
    for (Note &held : notes_) {
        if (held.used && held.channel == channel && held.note == note && !held.released) {
            Release(voices, held);
        }
    }
    if (bank_ == nullptr) {
        return;
    }
    // A place for it: a free one, else the oldest let go of, else the oldest (its voices sound on, unfollowed).
    Note *place = nullptr;
    for (Note &candidate : notes_) {
        if (!candidate.used) {
            place = &candidate;
            break;
        }
    }
    for (int pass = 0; pass < 2 && place == nullptr; pass++) {
        for (Note &candidate : notes_) {
            if ((pass == 1 || candidate.released) && (place == nullptr || candidate.started < place->started)) {
                place = &candidate;
            }
        }
    }
    Note &entry = *place;
    if (entry.used && !entry.released) {
        Release(voices, entry); // a note still sounding gives up its place: let go of, not left on for good
    }
    entry = Note{.used = true, .channel = channel, .note = note, .started = ++started_};
    const Key key = KeyFor(channel, note, velocity);
    entry.count = Resolve(*bank_, key, entry.layers);
    for (std::size_t i = 0; i < entry.count; i++) {
        entry.sounds[i] = voices.Start(entry.layers[i].wave->samples, Shape(key, entry.layers[i]));
    }
    if (entry.count == 0) {
        entry = Note{};
    }
}

void SequencePlayer::NoteOff(VoiceControl &voices, int channel, int note) {
    for (Note &held : notes_) {
        if (held.used && held.channel == channel && held.note == note && !held.released && !held.held) {
            if (channels_[channel].sustain) {
                held.held = true;
            } else {
                Release(voices, held);
            }
        }
    }
}

void SequencePlayer::Release(VoiceControl &voices, Note &note) {
    note.released = true;
    note.held = false;
    for (std::size_t i = 0; i < note.count; i++) {
        voices.Release(note.sounds[i]);
    }
}

void SequencePlayer::ReleaseAll(VoiceControl &voices) {
    for (Note &note : notes_) {
        if (note.used && !note.released) {
            Release(voices, note);
        }
    }
}

// Let go of and no longer followed: what they were played from may be going.
void SequencePlayer::ForgetAll(VoiceControl &voices) {
    ReleaseAll(voices);
    notes_ = {};
}

// A channel's notes as it now stands: their volume, pan and pitch.
void SequencePlayer::Update(VoiceControl &voices, int channel) {
    for (Note &note : notes_) {
        if (!note.used || note.channel != channel) {
            continue;
        }
        const Key key = KeyFor(channel, note.note, 127);
        for (std::size_t i = 0; i < note.count; i++) {
            // Its velocity's share is in the layer's gain already: the key's velocity here changes nothing Shape gives.
            const audio::Play play = Shape(key, note.layers[i]);
            voices.SetVolume(note.sounds[i], play.volume);
            voices.Place(note.sounds[i], play.placement);
            voices.SetPitch(note.sounds[i], play.pitch);
        }
    }
}

} // namespace noktus::audio
