// The sound of the radio on the computer's speakers: on the output that Windows uses for everything, but never on the radio's own, or what the
// radio hears would go back into it and on the air.
#pragma once
#include "shared/sound.h"
#include <memory>

class Speaker {
public:
    Speaker(int rate, const Str& radio_in, const Str& radio_out) : rate_(rate), in_(radio_in), out_(radio_out) {}
    // volume 0 to 1; open: not silenced. The answer: "" or why nothing is heard
    const Str& play(const snd::Samples& s, double volume, bool open) {
        const double now = u::mono_seconds();
        if (volume <= 0) { stream_.reset(); id_.clear(); problem_.clear(); gain_ = look_ = 0; return problem_; }
        try {
            if (now >= look_) {                              // Windows may have another output by now, such as headphones
                look_ = now + 2;
                const Str id = usual();
                if (id != id_ || !stream_) { stream_.reset(); id_ = id; begin(); }
            }
            if (!stream_) return problem_;
            const double queued = stream_->queued();
            if (queued > 0.5) return problem_;               // the two clocks differ a little, or the computer was busy: some is left out
            snd::Samples x;
            if (queued < 0.02) x.assign((size_t)(rate_ * 0.1), 0);   // a reserve, as the sound comes in pieces
            const double to = open ? volume * volume : 0, step = 1.0 / (0.01 * rate_);   // squared, as the ear hears; without clicks
            for (size_t i = s.size() - std::min(s.size(), (size_t)rate_ / 2); i < s.size(); i++) {   // after a sleep of the computer there is a lot: only the end
                const int16_t v = s[i];
                gain_ += std::clamp(to - gain_, -step, step);
                x.push_back((int16_t)std::lround(v * gain_));
            }
            stream_->put(x.data(), x.size());
            problem_.clear();
        } catch (std::exception& e) {
            stream_.reset();
            look_ = now + 3;
            problem_ = e.what();
        }
        return problem_;
    }
    // is this output the radio's? By its id, or by the device both ends belong to: "Speakers (USB Audio CODEC)", "Microphone (USB Audio CODEC)"
    static bool is_radio(const snd::Device& d, const Str& radio_out, const std::vector<Str>& radio_names) {
        if (!d.id.empty() && d.id == radio_out) return true;
        for (auto& n : radio_names) if (!n.empty() && part(n) == part(d.name)) return true;
        return radio_names.empty() && snd::radio_like(d.name);   // no sound device chosen yet
    }
private:
    static Str part(const Str& n) {
        const size_t a = n.find('('), b = n.rfind(')');
        return a != Str::npos && b != Str::npos && b > a + 1 ? n.substr(a + 1, b - a - 1) : n;
    }
    static Str usual() {
        if (!snd::test_dir().empty()) return "test-speakers";
        IMMDeviceEnumerator* e = nullptr;
        IMMDevice* d = nullptr;
        LPWSTR w = nullptr;
        Str id;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&e))) return id;
        if (SUCCEEDED(e->GetDefaultAudioEndpoint(eRender, eConsole, &d))) {
            if (SUCCEEDED(d->GetId(&w))) { id = u::N(w); CoTaskMemFree(w); }
            d->Release();
        }
        e->Release();
        return id;
    }
    void begin() {
        if (id_.empty()) throw snd::SoundError("Windows has no sound output for the speakers");
        std::vector<Str> radio;
        for (auto& d : snd::devices(true)) if (d.id == in_) radio.push_back(d.name);
        const auto outs = snd::devices(false);
        for (auto& d : outs) if (d.id == out_) radio.push_back(d.name);
        for (auto& d : outs) if (d.id == id_) {
            if (is_radio(d, out_, radio)) throw snd::SoundError("Speakers silent: the usual output of Windows is the radio. Choose your speakers in Windows Settings > System > Sound");
            stream_ = std::make_unique<snd::Stream>(d, rate_, 20, 40);
            return;
        }
        throw snd::SoundError("The sound output that Windows uses is not found");
    }
    int rate_;
    Str in_, out_, id_, problem_;
    std::unique_ptr<snd::Stream> stream_;
    double gain_ = 0, look_ = 0;
};
