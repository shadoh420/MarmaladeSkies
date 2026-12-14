#pragma once
#include <windows.h>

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
	float bassTime;            // monotonically advancing bass-integrated clock
	float midTime;             // monotonically advancing mid-integrated clock
	float trebleTime;          // monotonically advancing treble-integrated clock
	float beatTime;            // monotonically advancing beat-integrated clock
	bool active;               // true when audio capture is running
	bool excludingSelf;        // true if process-exclusion loopback is active
};

class AudioCapture {
public:
	AudioCapture();
	~AudioCapture();

	void start(bool excludeGameAudio);
	void stop();
	void setExcludeGameAudio(bool exclude);
	bool isExcludingGameAudio() const;

	// Call once per render frame on the game thread.
	void updateSnapshot(float dt, float gain, AudioSnapshot& out);

	const char* statusText() const;

private:
	static DWORD WINAPI threadProc(LPVOID param);
	void runLoop();
	void pushMonoSamples(const float* samples, int count);

	CRITICAL_SECTION lock_;
	HANDLE thread_;
	HANDLE stopEvent_;
	volatile LONG restartRequested_;
	volatile LONG excludeSelf_;
	volatile LONG running_;
	volatile LONG usingProcessExclude_;
	char status_[128];

	// Ring buffer written by audio thread, read by render thread.
	static const int RING_SIZE = 2048;
	float ring_[RING_SIZE];
	int ringWrite_;
	DWORD lastPacketTick_;
	int sampleRate_;

	// Render-thread analysis state.
	float smoothFft_[512];
	float peakGain_;
	float avgBass_;
	float beatValue_;
	float bassSmooth_;
	float midSmooth_;
	float trebleSmooth_;
	float energySmooth_;
	float bassTime_;
	float midTime_;
	float trebleTime_;
	float beatTime_;
};
