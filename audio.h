#pragma once
#include <windows.h>
#include <atomic>
#include <stddef.h>

// Captures system audio via WASAPI loopback (optionally excluding Tribes.exe's own audio
// on supported Windows builds) and produces a 512x2 Shadertoy-compatible audio texture:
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
	// Call start, stop and service on the game thread, outside DllMain.
	void stop();
	void service();
	void setExcludeGameAudio(bool exclude);

	// Call once per render frame on the game thread.
	void updateSnapshot(double dt, float gain, float speed, AudioSnapshot& out);

	// Thread-safe copy of the current WASAPI status string.
	void statusText(char* out, size_t outSize) const;

private:
	static DWORD WINAPI threadProc(LPVOID param);
	void runLoop(HANDLE stopEvent);
	void setStatus(const char* status, HANDLE unlessStopped = NULL);
	void resetCaptureHistory(int sampleRate);
	void resetRenderHistory();
	void pushMonoSamples(const float* samples, int count);

	mutable CRITICAL_SECTION lock_;
	HANDLE thread_;
	HANDLE stopEvent_;
	bool stopping_;
	bool startPending_;
	std::atomic<bool> workerFailed_;
	std::atomic<bool> restartRequested_;
	std::atomic<bool> excludeSelf_;
	char status_[128];

	// Worker-owned analysis history. The FFT covers overlapping 1024-sample windows.
	float ring_[1024];
	int ringWrite_;
	int samplesToAnalysis_;
	float avgRawBass_;

	struct AnalysisFrame {
		float magnitude[512];
		float wave[512];
		float rms;
	};
	// Published by the worker and copied by the game thread under lock_.
	AnalysisFrame latest_;
	float pendingBeat_;
	unsigned int generation_;
	unsigned int analysisSeq_;
	ULONGLONG lastPacketTick_;
	bool hasPacket_;
	int sampleRate_;

	// Render-thread analysis and smoothing. Clocks survive capture generations.
	AnalysisFrame cached_;
	unsigned int lastGeneration_;
	unsigned int lastAnalysisSeq_;
	bool lastStale_;
	float smoothFft_[512];
	float peakGain_;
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
