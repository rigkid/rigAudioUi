/**
 * @file
 * @brief Arm / record / stop of the capture input, with a clip lane for the take.
 */
#pragma once

#include "ClipPool.h"
#include "file/AudioWriter.h"

#include <cstdint>
#include <string>
#include <vector>

namespace rigkit {
class rigAudio;
}

namespace rigkit {
namespace audio {

/**
 * @brief Sample the capture input: live waveform, then a take with the clip lane.
 * @details Host supplies the destination folder and an optional ClipPool. Call
 * `pump()` every frame (from the app update, not only while the window is
 * visible) so a hidden window still finishes a take. The live lane is the
 * capture the host already opened (mic or loopback). Record writes that same
 * stream. The saved take is a clip lane: height, zoom, in/out, loop, speed.
 */
class Sampler {
	friend void drawSampler(Sampler& sampler);

  public:
	static constexpr int kLiveBins = 1024;
	static constexpr int kBinFrames = 256;

	void setAudio(rigAudio* audio);
	void setFolder(std::string folder);
	void setClipPool(ClipPool* pool);

	const std::string& folder() const { return m_folder; }
	bool armed() const { return m_armed; }
	bool recording() const { return m_recording; }
	const std::string& status() const { return m_status; }
	float recordSeconds() const { return m_recordSeconds; }
	const std::vector<WaveBin>& history() const { return m_hist; }
	int historyWrite() const { return m_histWrite; }
	int historyFill() const { return m_histFill; }
	int historyChannels() const { return m_channels; }

	/** @brief Open the capture monitor and fill the live waveform. */
	bool arm(bool on);
	/** @brief Start writing `{folder}/clip-N.wav`. Requires armed. */
	bool record();
	/** @brief Close the WAV, add it to the ClipPool, stay armed. */
	bool stop();

	/** @brief Drain the tap (UI thread). Safe when idle. */
	void pump();

  private:
	int nextClipIndex() const;
	void pushHistory(const float* interleaved, size_t floats);
	void drawLive();
	int resolveTake() const;

	rigAudio* m_audio = nullptr;
	ClipPool* m_pool = nullptr;
	std::string m_folder;
	WavStream m_wav;
	std::vector<float> m_chunk;
	std::vector<WaveBin> m_hist;
	int m_histWrite = 0;
	int m_histFill = 0;
	int m_acc = 0;
	int m_channels = 0;
	int m_rate = 0;
	float m_liveH = 140.f;
	int m_liveSpan = 0;	 ///< Visible bins. 0 fits everything captured.
	int m_liveShift = 0; ///< Bins the right edge sits behind the newest sample.
	bool m_liveFollow = true;
	bool m_armed = false;
	bool m_userOff = false;
	bool m_recording = false;
	float m_recordSeconds = 0.f;
	uint64_t m_recordFrames = 0;
	int m_nextIndex = 0;
	int m_retry = 0;
	int m_take = -1;
	std::string m_takePath;
	std::string m_status;
};

/**
 * @brief Arm / Record / Stop, a zoomable input waveform, and the last take.
 * @details Drag the bar under the input to change its height. Ctrl+wheel zooms.
 * The take uses the clip lane: in/out, loop, speed, play.
 */
void drawSampler(Sampler& sampler);

} // namespace audio
} // namespace rigkit
