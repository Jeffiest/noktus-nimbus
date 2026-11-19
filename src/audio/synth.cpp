#include "noktus/synth.hpp"

#include <algorithm>
#include <cmath>

namespace noktus::audio {

namespace {

constexpr float kWhole = 128.0f; // a bank's volume steps and a velocity's

bool Within(int value, int low, int high) { return value >= low && value <= high; }

} // namespace

int Synth::Curve(int curve, int velocity) {
    const int v = std::clamp(velocity, 0, 127);
    if (curve == 2) {
        return std::max(1, v * v / 127); // squared: soft keys softer
    }
    return v;
}

KeyId Synth::KeyOn(std::shared_ptr<const Bank> bank, const Key &key) {
    if (bank == nullptr || key.program < 0 || key.program >= static_cast<int>(bank->programs.size()) || !bank->programs[key.program].present) {
        return KeyId::None;
    }
    const BankProgram &program = bank->programs[key.program];
    Held               held{.bank = bank, .key = key};
    // A split's samples: through its sample set, or (a bank without sets) the one it names.
    const auto add = [&](const BankSplit &split, bool own_pitch) {
        std::vector<int> chosen;
        int              curve = 0;
        if (bank->sample_sets.empty()) {
            chosen.push_back(split.sample_set);
        } else if (split.sample_set >= 0 && split.sample_set < static_cast<int>(bank->sample_sets.size())) {
            const BankSampleSet &set = bank->sample_sets[split.sample_set];
            if (!Within(key.velocity, set.velocity_low, set.velocity_high)) {
                return;
            }
            chosen = set.samples;
            curve = set.velocity_curve;
        }
        for (const int index : chosen) {
            if (index < 0 || index >= static_cast<int>(bank->samples.size())) {
                continue;
            }
            const BankSample &sample = bank->samples[index];
            if (!Within(key.velocity, sample.velocity_low, sample.velocity_high) || sample.wave < 0 || sample.wave >= static_cast<int>(bank->waves.size()) ||
                bank->waves[sample.wave].samples == nullptr) {
                continue;
            }
            const int note = own_pitch ? sample.base_note : key.note;
            Layer     layer;
            layer.gain = static_cast<float>(Curve(curve, key.velocity)) / kWhole * static_cast<float>(program.volume) / kWhole *
                         static_cast<float>(split.volume) / kWhole * static_cast<float>(sample.volume) / kWhole;
            layer.pan = program.pan + split.pan + sample.pan - 3 * 64;
            layer.semitones = note - sample.base_note + program.transpose + split.transpose +
                              static_cast<double>(program.detune + split.detune + sample.detune) / kFinePerSemitone;
            layer.bend_low = split.bend_low;
            layer.bend_high = split.bend_high;
            const BankWave &wave = bank->waves[sample.wave];
            Play            play = Shape(held, layer);
            play.loop = wave.loops;
            // Bits 4 and 5 name the core: one, or whichever has more room.
            const std::uint8_t cores = (sample.spu_attribute >> 4) & 3;
            play.spu = Spu{.adsr1 = sample.adsr1, .adsr2 = sample.adsr2, .loop_start = wave.loop_start, .pools = static_cast<std::uint8_t>(cores == 1 || cores == 2 ? cores : 3)};
            layer.sound = engine_.Start(wave.samples, play);
            if (layer.sound != SoundId::None) {
                held.layers.push_back(layer);
            }
        }
    };
    bool keyed = false;
    for (const BankSplit &split : program.splits) {
        if (Within(key.note, split.key_low, split.key_high)) {
            add(split, false);
            keyed = true;
        }
    }
    if (!keyed && key.split_by_index && key.note >= 0 && key.note < static_cast<int>(program.splits.size())) {
        add(program.splits[key.note], true);
    }
    if (held.layers.empty()) {
        return KeyId::None;
    }
    std::lock_guard lock(mutex_);
    // Keys nobody asks after are forgotten once silent, now and then, so they don't pile up.
    if (++keyed_ % 64 == 0) {
        std::erase_if(held_, [&](const auto &entry) {
            return std::ranges::none_of(entry.second.layers, [&](const Layer &layer) { return engine_.Playing(layer.sound); });
        });
    }
    const std::uint64_t id = ++next_;
    held_.emplace(id, std::move(held));
    return static_cast<KeyId>(id);
}

// A layer's sound as the key now asks: its gain, its pan by the driver's law (the near side whole, the far falling to nothing 63 steps out), and
// its pitch with the bend.
Play Synth::Shape(const Held &held, const Layer &layer) const {
    Play play;
    play.bus = held.key.bus;
    play.volume = layer.gain * std::clamp(held.key.volume, 0.0f, 1.0f);
    const int offset = std::clamp(layer.pan + held.key.pan - 64, -63, 63);
    play.placement = {.kind = Placement::Kind::Front, .pan = static_cast<float>(offset) / 63.0f};
    const int bend = std::clamp(held.key.bend, 0, 16383) - 8192;
    int       range = bend < 0 ? layer.bend_low : layer.bend_high;
    if (layer.bend_low == 0 && layer.bend_high == 0) {
        range = held.key.bend_range;
    }
    const double semitones = layer.semitones + static_cast<double>(bend) / 8192.0 * range / kFinePerSemitone;
    play.pitch = static_cast<float>(std::exp2(semitones / 12.0));
    return play;
}

void Synth::Apply(Held &held) {
    for (const Layer &layer : held.layers) {
        const Play play = Shape(held, layer);
        engine_.SetVolume(layer.sound, play.volume);
        engine_.Place(layer.sound, play.placement);
        engine_.SetPitch(layer.sound, play.pitch);
    }
}

void Synth::KeyOff(KeyId key) {
    std::lock_guard lock(mutex_);
    if (const auto found = held_.find(static_cast<std::uint64_t>(key)); found != held_.end()) {
        for (const Layer &layer : found->second.layers) {
            engine_.Release(layer.sound);
        }
    }
}

void Synth::Stop(KeyId key) {
    std::lock_guard lock(mutex_);
    if (const auto found = held_.find(static_cast<std::uint64_t>(key)); found != held_.end()) {
        for (const Layer &layer : found->second.layers) {
            engine_.Stop(layer.sound);
        }
        held_.erase(found);
    }
}

void Synth::SetVolume(KeyId key, float volume) {
    std::lock_guard lock(mutex_);
    if (const auto found = held_.find(static_cast<std::uint64_t>(key)); found != held_.end()) {
        found->second.key.volume = volume;
        Apply(found->second);
    }
}

void Synth::SetPan(KeyId key, int pan) {
    std::lock_guard lock(mutex_);
    if (const auto found = held_.find(static_cast<std::uint64_t>(key)); found != held_.end()) {
        found->second.key.pan = pan;
        Apply(found->second);
    }
}

void Synth::SetBend(KeyId key, int bend) {
    std::lock_guard lock(mutex_);
    if (const auto found = held_.find(static_cast<std::uint64_t>(key)); found != held_.end()) {
        found->second.key.bend = bend;
        Apply(found->second);
    }
}

bool Synth::Sounding(KeyId key) {
    std::lock_guard lock(mutex_);
    const auto      found = held_.find(static_cast<std::uint64_t>(key));
    if (found == held_.end()) {
        return false;
    }
    const bool sounding = std::ranges::any_of(found->second.layers, [&](const Layer &layer) { return engine_.Playing(layer.sound); });
    if (!sounding) {
        held_.erase(found); // forgotten once silent
    }
    return sounding;
}

} // namespace noktus::audio
