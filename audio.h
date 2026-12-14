#pragma once
#include <windows.h>
#include <atomic>
#include <stddef.h>

// Captures system audio via WASAPI loopback (optionally excluding Tribes.exe's own audio
// on Windows 10 21H2+ / Windows 11) and produces a 512x2 Shadertoy-compatible audio texture:
//   row 0 (y = 0): 512-bin log-magnitude FFT spectrum [0..255]
//   row 1 (y = 1): 512-sample time-domain waveform   [0..255] (128 = silence)
// plus smoothed band levels (bass, mid, treble, energy, beat) with automatic gain control.

struct AudioSnapshot {
	unsigned char tex[2][512]; // row 0 = FFT spectrum, row 1 = waveform
	float bass;                // 0..1+ low frequency energy
	float mid;                 // 0..1+ mid frequency energy
	float treble;              // 0..1+ high frequency energy
	float energy;              // 0..1+ overall level
	float beat;                // 0..1 decaying beat pulse
	float bassTime;            // audio-integrated bass clock
	float midTime;             // audio-integrated mid clock
	float trebleTime;          // audio-integrated treble clock
	float beatTime;            // audio-integrated beat clock
	int sampleRate;            // active capture sample rate (Hz)
};

class AudioCapture {
public:
	AudioCapture();
	~AudioCapture();

	void start(bool excludeGameAudio);
	// Safe to call from the game thread (e.g. Disable()); NEVER call from DllMain.
	void stop();
	void setExcludeGameAudio(bool exclude);

	// Call once per render frame on the game thread.
	void updateSnapshot(double dt, float gain, float speed, AudioSnapshot& out);

	// Thread-safe copy of the current WASAPI status string.
	void statusText(char* out, size_t outSize) const;

private:
	static DWORD WINAPI threadProc(LPVOID param);
	void runLoop();
	void pushMonoSamples(const float* samples, int count);

	mutable CRITICAL_SECTION lock_;
	HANDLE thread_;
	HANDLE stopEvent_;
	std::atomic<bool> restartRequested_;
	std::atomic<bool> excludeSelf_;
	std::atomic<bool> running_;
	char status_[128];

	// Ring buffer written by audio thread, read by render thread.
	static const int RING_SIZE = 4096;
	float ring_[RING_SIZE];
	int ringWrite_;
	unsigned int ringSeq_;
	DWORD lastPacketTick_;
	int sampleRate_;

	// Render-thread cached FFT & analysis state.
	unsigned int lastRingSeq_;
	bool lastStale_;
	float rawMag_[512];
	float waveCache_[512];
	float cachedRms_;

	float smoothFft_[512];
	float peakGain_;
	float avgRawBass_;
	float beatValue_;
	float bassSmooth_;
	float midSmooth_;
	float trebleSmooth_;
	float energySmooth_;
	double bassTime_;
	double midTime_;
	double trebleTime_;
	double beatTime_;
};
