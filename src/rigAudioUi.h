#pragma once

#include "core/pack/IPack.h"

namespace rigkit {

/**
 * @brief ImGui widgets over `rigAudio` types.
 * @details Drawing helpers live in `rigkit::audio` (`AudioDraw.h`, `ClipPool.h`,
 * `Sampler.h`). This pack is a link seam so hosts can depend on widgets without
 * putting ImGui in `rigAudio` or audio types in `rigImGui`.
 */
class rigAudioUi : public IPack {
  public:
	rigAudioUi();
	bool init() override;
};

} // namespace rigkit
