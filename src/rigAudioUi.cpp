#include "rigAudioUi.h"

#include "core/pack/PackRegistry.h"

#include <memory>
#include <spdlog/spdlog.h>

namespace rigkit {

rigAudioUi::rigAudioUi() : IPack("rigAudioUi") {}

bool rigAudioUi::init() {
	spdlog::info("[rigAudioUi] init");
	return true;
}

} // namespace rigkit

namespace {
struct rigAudioUiRegistrar {
	rigAudioUiRegistrar() {
		rigkit::PackRegistry::instance().addFactory("rigAudioUi", []() {
			return std::shared_ptr<rigkit::IPack>(std::make_shared<rigkit::rigAudioUi>());
		});
	}
};
static rigAudioUiRegistrar rigAudioUi_auto_reg;
} // namespace
