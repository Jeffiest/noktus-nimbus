#include "noktus/synth.hpp"

#include <algorithm>
#include <cmath>

namespace noktus::audio {

namespace {

constexpr float kWhole = 128.0f; // a bank's volume steps and a velocity's

bool Within(int value, int low, int high) { return value >= low && value <= high; }

} // namespace

int VelocityCurve(int curve, int velocity) {
    const int v = std::clamp(velocity, 0, 127);
    if (curve == 2) {
        return std::max(1, v * v / 127); // squared: soft keys softer
    }
    return v;
}

std::size_t Resolve(const Bank &bank, const Key &key, std::span<KeyLayer, kMostLayers> out) {
    if (key.program < 0 || key.program >= static_cast<int>(bank.programs.size()) || !bank.programs[key.program].present) {
        return 0;
    }
    const BankProgram &program = bank.programs[key.program];
    std::size_t        count = 0;
    const auto         sample_at = [&](const BankSplit &split, int index, int curve, bool own_pitch) {
        if (count >= out.size() || index < 0 || index >= static_cast<int>(bank.samples.size())) {
            return;
        }
        const BankSample &sample = bank.samples[index];
        if (!Within(key.velocity, sample.velocity_low, sample.velocity_high) || sample.wave < 0 || sample.wave >= static_cast<int>(bank.waves.size()) ||
            bank.waves[sample.wave].samples == nullptr) {
            return;
        }
        const int note = own_pitch ? sample.base_note : key.note;
        KeyLayer &layer = out[count++];
        layer.wave = &bank.waves[sample.wave];
        layer.gain = static_cast<float>(VelocityCurve(curve, key.velocity)) / kWhole * static_cast<float>(program.volume) / kWhole *
                     static_cast<float>(split.volume) / kWhole * static_cast<float>(sample.volume) / kWhole;
        layer.pan = program.pan + split.pan + sample.pan - 3 * 64;
        layer.semitones = note - sample.base_note + program.transpose + split.transpose +
                          static_cast<double>(program.detune + split.detune + sample.detune) / kFinePerSemitone;
        layer.bend_low = split.bend_low;
        layer.bend_high = split.bend_high;
        // Bits 4 and 5 name the core: one, or whichever has more room.
        const std::uint8_t cores = (sample.spu_attribute >> 4) & 3;
        layer.spu = Spu{.adsr1 = sample.adsr1,
                        .adsr2 = sample.adsr2,
                        .loop_start = layer.wave->loop_start,
                        .mix = static_cast<std::uint8_t>(sample.spu_attribute & 0x0F),
                        .pools = static_cast<std::uint8_t>(cores == 1 || cores == 2 ? cores : 3)};
    };
    // A split's samples: through its sample set, or (a bank without sets) the one it names.
    const auto split_samples = [&](const BankSplit &split, bool own_pitch) {
        if (bank.sample_sets.empty()) {
            sample_at(split, split.sample_set, 0, own_pitch);
            return;
        }
        if (split.sample_set < 0 || split.sample_set >= static_cast<int>(bank.sample_sets.size())) {
            return;
        }
        const BankSampleSet &set = bank.sample_sets[split.sample_set];
        if (!Within(key.velocity, set.velocity_low, set.velocity_high)) {
            return;
        }
        for (const int index : set.samples) {
            sample_at(split, index, set.velocity_curve, own_pitch);
        }
    };
    bool keyed = false;
    for (const BankSplit &split : program.splits) {
        if (Within(key.note, split.key_low, split.key_high)) {
            split_samples(split, false);
            keyed = true;
        }
    }
    if (!keyed && key.split_by_index && key.note >= 0 && key.note < static_cast<int>(program.splits.size())) {
        split_samples(program.splits[key.note], true);
    }
    return count;
}

Play Shape(const Key &key, const KeyLayer &layer) {
    Play play;
    play.bus = key.bus;
    play.volume = layer.gain * std::clamp(key.volume, 0.0f, 1.0f);
    const int offset = std::clamp(layer.pan + key.pan - 64, -63, 63);
    play.placement = {.kind = key.position ? Placement::Kind::Positioned : Placement::Kind::Front,
                      .pan = static_cast<float>(offset) / 63.0f,
                      .position = key.position.value_or(Point{}),
                      .size = key.size};
    const int bend = std::clamp(key.bend, 0, 16383) - 8192;
    int       range = bend < 0 ? layer.bend_low : layer.bend_high;
    if (layer.bend_low == 0 && layer.bend_high == 0) {
        range = key.bend_range;
    }
    const double semitones = layer.semitones + static_cast<double>(bend) / 8192.0 * range / kFinePerSemitone;
    play.pitch = static_cast<float>(std::exp2(semitones / 12.0));
    play.loop = layer.wave != nullptr && layer.wave->loops;
    play.spu = layer.spu;
    return play;
}

KeyId Synth::KeyOn(std::shared_ptr<const Bank> bank, const Key &key) {
    if (bank == nullptr) {
        return KeyId::None;
    }
    Held held{.bank = bank, .key = key};
    held.count = Resolve(*bank, key, held.layers);
    std::size_t sounding = 0;
    for (std::size_t i = 0; i < held.count; i++) {
        held.sounds[i] = engine_.Start(held.layers[i].wave->samples, Shape(key, held.layers[i]));
        sounding += held.sounds[i] != SoundId::None ? 1 : 0;
    }
    if (sounding == 0) {
        return KeyId::None;
    }
    std::lock_guard lock(mutex_);
    // Keys nobody asks after are forgotten once silent, now and then, so they don't pile up.
    if (++keyed_ % 64 == 0) {
        std::erase_if(held_, [&](const auto &entry) {
            return std::none_of(entry.second.sounds.begin(), entry.second.sounds.begin() + static_cast<std::ptrdiff_t>(entry.second.count),
                                [&](SoundId sound) { return engine_.Playing(sound); });
        });
    }
    const std::uint64_t id = ++next_;
    held_.emplace(id, std::move(held));
    return static_cast<KeyId>(id);
}

void Synth::Apply(Held &held) {
    for (std::size_t i = 0; i < held.count; i++) {
        const Play play = Shape(held.key, held.layers[i]);
        engine_.SetVolume(held.sounds[i], play.volume);
        engine_.Place(held.sounds[i], play.placement);
        engine_.SetPitch(held.sounds[i], play.pitch);
    }
}

void Synth::KeyOff(KeyId key) {
    std::lock_guard lock(mutex_);
    if (const auto found = held_.find(static_cast<std::uint64_t>(key)); found != held_.end()) {
        for (std::size_t i = 0; i < found->second.count; i++) {
            engine_.Release(found->second.sounds[i]);
        }
    }
}

void Synth::Stop(KeyId key) {
    std::lock_guard lock(mutex_);
    if (const auto found = held_.find(static_cast<std::uint64_t>(key)); found != held_.end()) {
        for (std::size_t i = 0; i < found->second.count; i++) {
            engine_.Stop(found->second.sounds[i]);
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

void Synth::SetPosition(KeyId key, const std::optional<Point> &position) {
    std::lock_guard lock(mutex_);
    if (const auto found = held_.find(static_cast<std::uint64_t>(key)); found != held_.end()) {
        found->second.key.position = position;
        Apply(found->second);
    }
}

bool Synth::Sounding(KeyId key) {
    std::lock_guard lock(mutex_);
    const auto      found = held_.find(static_cast<std::uint64_t>(key));
    if (found == held_.end()) {
        return false;
    }
    const Held &held = found->second;
    const bool  sounding =
        std::any_of(held.sounds.begin(), held.sounds.begin() + static_cast<std::ptrdiff_t>(held.count), [&](SoundId sound) { return engine_.Playing(sound); });
    if (!sounding) {
        held_.erase(found); // forgotten once silent
    }
    return sounding;
}

} // namespace noktus::audio
