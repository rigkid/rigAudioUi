/**
 * @file
 * @brief Arm / record / stop capture of the mixer post-fader output tap.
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
 * @brief Drain `Mixer::takeOutputTap` into a live waveform, and into a WAV while recording.
 * @details Host supplies the destination folder and an optional ClipPool. Call
 * `pump()` every frame (from the app update, not only while the window is
 * visible) so a hidden window still finishes a take.
 */
class Sampler {
  public:
	static constexpr int kRingBins = 512;

	void setAudio(rigAudio* audio);
	void setFolder(std::string folder);
	void setClipPool(ClipPool* pool);

	const std::string& folder() const { return m_folder; }
	bool armed() const { return m_armed; }
	bool recording() const { return m_recording; }
	const std::string& status() const { return m_status; }
	float recordSeconds() const { return m_recordSeconds; }
	const std::vector<float>& ring() const { return m_ring; }
	/** @brief Index of the next write in `ring()` (oldest sample). */
	int ringWrite() const { return m_ringWrite; }

	/**
	 * @brief Open the output tap and fill the live waveform. Starts the mixer if idle.
	 */
	bool arm(bool on);
	/** @brief Start writing `{folder}/clip-N.wav`. Requires armed. */
	bool record();
	/** @brief Close the WAV, add it to the ClipPool, stay armed. */
	bool stop();

	/** @brief Drain the tap (UI thread). Safe when idle. */
	void pump();

  private:
	int nextClipIndex() const;
	void pushRing(const float* interleaved, size_t floats);

	rigAudio* m_audio = nullptr;
	ClipPool* m_pool = nullptr;
	std::string m_folder;
	WavStream m_wav;
	std::vector<float> m_chunk;
	std::vector<float> m_ring;
	int m_ringWrite = 0;
	bool m_armed = false;
	bool m_recording = false;
	float m_recordSeconds = 0.f;
	uint64_t m_recordFrames = 0;
	int m_nextIndex = 0;
	std::string m_status;
};

/** @brief Arm / Record / Stop buttons plus the scrolling live waveform. */
void drawSampler(Sampler& sampler);

} // namespace audio
} // namespace rigkit
