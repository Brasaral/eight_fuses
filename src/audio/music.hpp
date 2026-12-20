#pragma once
#include <memory>

#include "assets/sound_files.hpp"

namespace md {

// Something that fills stereo float frames (interleaved L R) at the mixer rate.
class MusicSource {
public:
    virtual ~MusicSource() = default;
    // Adds into `out` (does not overwrite).
    virtual void render(float* out, int frames, float gain) = 0;
    virtual bool finished() const = 0;
};

// AdLib music: drives an emulated OPL2 (YM3812) like Creative's SBFMDRV.
std::unique_ptr<MusicSource> make_cmf_player(const CmfSong& song, int rate, bool loop);

// 4-channel ProTracker module, Amiga-style panning.
std::unique_ptr<MusicSource> make_mod_player(const ModSong& song, int rate, bool loop);

}  // namespace md
