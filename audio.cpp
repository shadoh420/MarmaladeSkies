#define WIN32_LEAN_AND_MEAN
#include "audio.h"

#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#pragma comment(lib, "ole32.lib")

// Windows 10 21H2+ (Build 20348+) process loopback definitions, defined inline so this
// builds cleanly with older Windows SDK headers too.
#ifndef AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK
enum MS_AUDIOCLIENT_ACTIVATION_TYPE {
	MS_AUDIOCLIENT_ACTIVATION_TYPE_DEFAULT = 0,
	MS_AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK = 1
};
enum MS_PROCESS_LOOPBACK_MODE {
	MS_PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE = 0,
	MS_PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE = 1
};
struct MS_AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS {
	DWORD TargetProcessId;
	MS_PROCESS_LOOPBACK_MODE ProcessLoopbackMode;
};
struct MS_AUDIOCLIENT_ACTIVATION_PARAMS {
	MS_AUDIOCLIENT_ACTIVATION_TYPE ActivationType;
	union {
		MS_AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS ProcessLoopbackParams;
	};
};
#else
typedef AUDIOCLIENT_ACTIVATION_TYPE MS_AUDIOCLIENT_ACTIVATION_TYPE;
typedef PROCESS_LOOPBACK_MODE MS_PROCESS_LOOPBACK_MODE;
typedef AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS MS_AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS;
typedef AUDIOCLIENT_ACTIVATION_PARAMS MS_AUDIOCLIENT_ACTIVATION_PARAMS;
#define MS_AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK
#define MS_PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE
#endif

static const wchar_t* VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK_STR = L"VAD\\Process_Loopback";

typedef HRESULT(WINAPI* ActivateAudioInterfaceAsyncFn)(
	LPCWSTR deviceInterfacePath,
	REFIID riid,
	PROPVARIANT* activationParams,
	IActivateAudioInterfaceCompletionHandler* completionHandler,
	IActivateAudioInterfaceAsyncOperation** activationOperation);

// Minimal COM completion handler for ActivateAudioInterfaceAsync.
class LoopbackActivateHandler : public IActivateAudioInterfaceCompletionHandler {
public:
	LoopbackActivateHandler() : ref_(1), hr_(E_FAIL), client_(NULL) {
		event_ = CreateEventW(NULL, TRUE, FALSE, NULL);
	}
	~LoopbackActivateHandler() {
		if (client_) client_->Release();
		if (event_) CloseHandle(event_);
	}

	ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); }
	ULONG STDMETHODCALLTYPE Release() override {
		ULONG r = InterlockedDecrement(&ref_);
		if (r == 0) delete this;
		return r;
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
		if (!ppv) return E_POINTER;
		if (riid == __uuidof(IUnknown) || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
			*ppv = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
			AddRef();
			return S_OK;
		}
		if (riid == __uuidof(IAgileObject)) {
			*ppv = static_cast<IUnknown*>(this);
			AddRef();
			return S_OK;
		}
		*ppv = NULL;
		return E_NOINTERFACE;
	}

	HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
		HRESULT actHr = E_FAIL;
		IUnknown* unk = NULL;
		HRESULT hr = op->GetActivateResult(&actHr, &unk);
		if (SUCCEEDED(hr) && SUCCEEDED(actHr) && unk) {
			hr_ = unk->QueryInterface(__uuidof(IAudioClient), (void**)&client_);
			unk->Release();
		} else {
			hr_ = FAILED(hr) ? hr : actHr;
		}
		if (event_) SetEvent(event_);
		return S_OK;
	}

	bool wait(DWORD ms, IAudioClient** outClient) {
		if (!event_) return false;
		if (WaitForSingleObject(event_, ms) != WAIT_OBJECT_0) return false;
		if (FAILED(hr_) || !client_) return false;
		*outClient = client_;
		client_->AddRef();
		return true;
	}

private:
	LONG ref_;
	HANDLE event_;
	HRESULT hr_;
	IAudioClient* client_;
};

// Try process-tree exclusion loopback (ignores Tribes.exe audio).
static bool createProcessExcludeClient(IAudioClient** outClient, WAVEFORMATEX* outFmt) {
	HMODULE mmdev = LoadLibraryA("mmdevapi.dll");
	if (!mmdev) return false;
	auto fn = (ActivateAudioInterfaceAsyncFn)GetProcAddress(mmdev, "ActivateAudioInterfaceAsync");
	if (!fn) {
		FreeLibrary(mmdev);
		return false;
	}

	MS_AUDIOCLIENT_ACTIVATION_PARAMS params;
	memset(&params, 0, sizeof(params));
	params.ActivationType = MS_AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
	params.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();
	params.ProcessLoopbackParams.ProcessLoopbackMode = MS_PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;

	PROPVARIANT prop;
	memset(&prop, 0, sizeof(prop));
	prop.vt = VT_BLOB;
	prop.blob.cbSize = sizeof(params);
	prop.blob.pBlobData = (BYTE*)&params;

	LoopbackActivateHandler* handler = new LoopbackActivateHandler();
	IActivateAudioInterfaceAsyncOperation* asyncOp = NULL;
	HRESULT hr = fn(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK_STR, __uuidof(IAudioClient), &prop, handler, &asyncOp);

	bool ok = false;
	IAudioClient* client = NULL;
	if (SUCCEEDED(hr) && handler->wait(1500, &client)) {
		// Process loopback does not support GetMixFormat; specify IEEE float stereo 48 kHz.
		memset(outFmt, 0, sizeof(*outFmt));
		outFmt->wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
		outFmt->nChannels = 2;
		outFmt->nSamplesPerSec = 48000;
		outFmt->wBitsPerSample = 32;
		outFmt->nBlockAlign = (outFmt->nChannels * outFmt->wBitsPerSample) / 8;
		outFmt->nAvgBytesPerSec = outFmt->nSamplesPerSec * outFmt->nBlockAlign;

		hr = client->Initialize(
			AUDCLNT_SHAREMODE_SHARED,
			AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
			200000, // 20 ms buffer
			0,
			outFmt,
			NULL);
		if (SUCCEEDED(hr)) {
			*outClient = client;
			ok = true;
		} else {
			client->Release();
		}
	}

	if (asyncOp) asyncOp->Release();
	handler->Release();
	FreeLibrary(mmdev);
	return ok;
}

// Standard default-device WASAPI loopback (captures all system audio).
static bool createDefaultLoopbackClient(IAudioClient** outClient, WAVEFORMATEX* outFmt) {
	IMMDeviceEnumerator* enumerator = NULL;
	HRESULT hr = CoCreateInstance(
		__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
		__uuidof(IMMDeviceEnumerator), (void**)&enumerator);
	if (FAILED(hr) || !enumerator) return false;

	IMMDevice* device = NULL;
	hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
	enumerator->Release();
	if (FAILED(hr) || !device) return false;

	IAudioClient* client = NULL;
	hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&client);
	device->Release();
	if (FAILED(hr) || !client) return false;

	WAVEFORMATEX* mixFmt = NULL;
	hr = client->GetMixFormat(&mixFmt);
	if (FAILED(hr) || !mixFmt) {
		client->Release();
		return false;
	}

	// Copy basic fields; we inspect format tag / subformat when decoding packets.
	WAVEFORMATEXTENSIBLE fmtEx;
	memset(&fmtEx, 0, sizeof(fmtEx));
	if (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mixFmt->cbSize >= 22) {
		memcpy(&fmtEx, mixFmt, sizeof(fmtEx));
		// Convert to simple tag in outFmt so our decoder knows float vs PCM16.
		*outFmt = *mixFmt;
		if (IsEqualGUID(fmtEx.SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT))
			outFmt->wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
		else if (IsEqualGUID(fmtEx.SubFormat, KSDATAFORMAT_SUBTYPE_PCM))
			outFmt->wFormatTag = WAVE_FORMAT_PCM;
	} else {
		*outFmt = *mixFmt;
	}

	hr = client->Initialize(
		AUDCLNT_SHAREMODE_SHARED,
		AUDCLNT_STREAMFLAGS_LOOPBACK,
		200000, // 20 ms
		0,
		mixFmt,
		NULL);
	CoTaskMemFree(mixFmt);

	if (FAILED(hr)) {
		client->Release();
		return false;
	}
	*outClient = client;
	return true;
}

// ---------------------------------------------------------------------------------------
// AudioCapture

AudioCapture::AudioCapture()
	: thread_(NULL), stopEvent_(NULL), restartRequested_(0), excludeSelf_(1),
	  running_(0), usingProcessExclude_(0), ringWrite_(0), lastPacketTick_(0),
	  sampleRate_(48000), peakGain_(0.25f), avgBass_(0.05f), beatValue_(0.0f),
	  bassSmooth_(0.0f), midSmooth_(0.0f), trebleSmooth_(0.0f), energySmooth_(0.0f),
	  bassTime_(0.0f), midTime_(0.0f), trebleTime_(0.0f), beatTime_(0.0f) {
	InitializeCriticalSection(&lock_);
	memset(ring_, 0, sizeof(ring_));
	memset(smoothFft_, 0, sizeof(smoothFft_));
	strcpy_s(status_, "not started");
}

AudioCapture::~AudioCapture() {
	stop();
	DeleteCriticalSection(&lock_);
}

void AudioCapture::start(bool excludeGameAudio) {
	if (thread_) return;
	InterlockedExchange(&excludeSelf_, excludeGameAudio ? 1 : 0);
	InterlockedExchange(&restartRequested_, 0);
	stopEvent_ = CreateEventW(NULL, TRUE, FALSE, NULL);
	thread_ = CreateThread(NULL, 0, threadProc, this, 0, NULL);
}

void AudioCapture::stop() {
	if (!thread_) return;
	if (stopEvent_) SetEvent(stopEvent_);
	WaitForSingleObject(thread_, 2000);
	CloseHandle(thread_);
	thread_ = NULL;
	if (stopEvent_) {
		CloseHandle(stopEvent_);
		stopEvent_ = NULL;
	}
	InterlockedExchange(&running_, 0);
}

void AudioCapture::setExcludeGameAudio(bool exclude) {
	LONG val = exclude ? 1 : 0;
	if (InterlockedExchange(&excludeSelf_, val) != val) {
		InterlockedExchange(&restartRequested_, 1);
	}
}

bool AudioCapture::isExcludingGameAudio() const {
	return InterlockedCompareExchange((LONG*)&usingProcessExclude_, 0, 0) != 0;
}

const char* AudioCapture::statusText() const {
	return status_;
}

DWORD WINAPI AudioCapture::threadProc(LPVOID param) {
	AudioCapture* self = (AudioCapture*)param;
	HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	self->runLoop();
	if (SUCCEEDED(co)) CoUninitialize();
	return 0;
}

void AudioCapture::pushMonoSamples(const float* samples, int count) {
	if (count <= 0) return;
	EnterCriticalSection(&lock_);
	for (int i = 0; i < count; i++) {
		ring_[ringWrite_] = samples[i];
		ringWrite_ = (ringWrite_ + 1) & (RING_SIZE - 1);
	}
	lastPacketTick_ = GetTickCount();
	LeaveCriticalSection(&lock_);
}

void AudioCapture::runLoop() {
	float monoBuf[2048];

	while (WaitForSingleObject(stopEvent_, 0) != WAIT_OBJECT_0) {
		InterlockedExchange(&restartRequested_, 0);

		IAudioClient* client = NULL;
		WAVEFORMATEX fmt;
		memset(&fmt, 0, sizeof(fmt));

		bool wantExclude = InterlockedCompareExchange(&excludeSelf_, 0, 0) != 0;
		bool excluded = false;

		if (wantExclude && createProcessExcludeClient(&client, &fmt)) {
			excluded = true;
		} else if (!createDefaultLoopbackClient(&client, &fmt)) {
			EnterCriticalSection(&lock_);
			strcpy_s(status_, "WASAPI init failed (retrying)");
			LeaveCriticalSection(&lock_);
			InterlockedExchange(&running_, 0);
			InterlockedExchange(&usingProcessExclude_, 0);
			if (WaitForSingleObject(stopEvent_, 1000) == WAIT_OBJECT_0) break;
			continue;
		}

		IAudioCaptureClient* capture = NULL;
		HRESULT hr = client->GetService(__uuidof(IAudioCaptureClient), (void**)&capture);
		if (FAILED(hr) || !capture) {
			client->Release();
			if (WaitForSingleObject(stopEvent_, 500) == WAIT_OBJECT_0) break;
			continue;
		}

		hr = client->Start();
		if (FAILED(hr)) {
			capture->Release();
			client->Release();
			if (WaitForSingleObject(stopEvent_, 500) == WAIT_OBJECT_0) break;
			continue;
		}

		EnterCriticalSection(&lock_);
		sampleRate_ = (fmt.nSamplesPerSec > 0) ? (int)fmt.nSamplesPerSec : 48000;
		snprintf(status_, sizeof(status_), "WASAPI %s (%d Hz, %d ch)",
			excluded ? "loopback (Tribes SFX excluded)" : "system loopback",
			(int)fmt.nSamplesPerSec, (int)fmt.nChannels);
		LeaveCriticalSection(&lock_);

		InterlockedExchange(&running_, 1);
		InterlockedExchange(&usingProcessExclude_, excluded ? 1 : 0);

		const int ch = (fmt.nChannels > 0) ? fmt.nChannels : 2;
		const float invCh = 1.0f / (float)ch;
		const bool isFloat = (fmt.wFormatTag == WAVE_FORMAT_IEEE_FLOAT && fmt.wBitsPerSample == 32);
		const bool isPcm16 = (fmt.wFormatTag == WAVE_FORMAT_PCM && fmt.wBitsPerSample == 16);

		while (WaitForSingleObject(stopEvent_, 8) != WAIT_OBJECT_0) {
			if (InterlockedCompareExchange(&restartRequested_, 0, 0) != 0)
				break;

			UINT32 packetFrames = 0;
			hr = capture->GetNextPacketSize(&packetFrames);
			if (FAILED(hr))
				break; // Device changed or invalidated -> re-init

			while (packetFrames > 0) {
				BYTE* data = NULL;
				UINT32 frames = 0;
				DWORD flags = 0;
				hr = capture->GetBuffer(&data, &frames, &flags, NULL, NULL);
				if (FAILED(hr))
					break;

				UINT32 offset = 0;
				while (offset < frames) {
					UINT32 chunk = frames - offset;
					if (chunk > 2048) chunk = 2048;

					if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
						memset(monoBuf, 0, chunk * sizeof(float));
					} else if (isFloat) {
						const float* src = (const float*)data + offset * ch;
						for (UINT32 i = 0; i < chunk; i++) {
							float s = 0.0f;
							for (int c = 0; c < ch; c++) s += src[i * ch + c];
							monoBuf[i] = s * invCh;
						}
					} else if (isPcm16) {
						const short* src = (const short*)data + offset * ch;
						for (UINT32 i = 0; i < chunk; i++) {
							float s = 0.0f;
							for (int c = 0; c < ch; c++) s += (float)src[i * ch + c] * (1.0f / 32768.0f);
							monoBuf[i] = s * invCh;
						}
					} else {
						memset(monoBuf, 0, chunk * sizeof(float));
					}

					pushMonoSamples(monoBuf, (int)chunk);
					offset += chunk;
				}

				capture->ReleaseBuffer(frames);
				hr = capture->GetNextPacketSize(&packetFrames);
				if (FAILED(hr))
					break;
			}
			if (FAILED(hr))
				break;
		}

		client->Stop();
		capture->Release();
		client->Release();
		InterlockedExchange(&running_, 0);
	}
}

// ---------------------------------------------------------------------------------------
// In-place radix-2 Cooley-Tukey FFT (N = 1024)

static void fft1024(float* re, float* im) {
	const int N = 1024;
	// Bit-reversal permutation
	for (int i = 1, j = 0; i < N; i++) {
		int bit = N >> 1;
		for (; j & bit; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) {
			float tr = re[i]; re[i] = re[j]; re[j] = tr;
			float ti = im[i]; im[i] = im[j]; im[j] = ti;
		}
	}
	const float PI = 3.14159265358979323846f;
	for (int len = 2; len <= N; len <<= 1) {
		float ang = -2.0f * PI / (float)len;
		float wlenR = cosf(ang);
		float wlenI = sinf(ang);
		int half = len >> 1;
		for (int i = 0; i < N; i += len) {
			float wR = 1.0f, wI = 0.0f;
			for (int j = 0; j < half; j++) {
				int u = i + j;
				int v = u + half;
				float vr = re[v] * wR - im[v] * wI;
				float vi = re[v] * wI + im[v] * wR;
				re[v] = re[u] - vr;
				im[v] = im[u] - vi;
				re[u] += vr;
				im[u] += vi;
				float nextR = wR * wlenR - wI * wlenI;
				wI = wR * wlenI + wI * wlenR;
				wR = nextR;
			}
		}
	}
}

static inline float clampf(float x, float lo, float hi) {
	return x < lo ? lo : (x > hi ? hi : x);
}

void AudioCapture::updateSnapshot(float dt, float gain, AudioSnapshot& out) {
	if (dt < 0.001f) dt = 0.001f;
	if (dt > 0.1f) dt = 0.1f;

	float re[1024];
	float im[1024];
	float wave[512];
	int sampleRate = 48000;
	bool stale = false;

	EnterCriticalSection(&lock_);
	DWORD now = GetTickCount();
	stale = (lastPacketTick_ == 0) || ((now - lastPacketTick_) > 150);
	sampleRate = sampleRate_;
	int w = ringWrite_;
	for (int i = 0; i < 1024; i++) {
		int idx = (w - 1024 + i) & (RING_SIZE - 1);
		re[i] = stale ? 0.0f : ring_[idx];
		im[i] = 0.0f;
	}
	for (int i = 0; i < 512; i++) {
		int idx = (w - 512 + i) & (RING_SIZE - 1);
		wave[i] = stale ? 0.0f : ring_[idx];
	}
	LeaveCriticalSection(&lock_);

	// Measure RMS energy & update automatic gain control
	float sumSq = 0.0f;
	for (int i = 0; i < 512; i++) sumSq += wave[i] * wave[i];
	float rms = sqrtf(sumSq * (1.0f / 512.0f));

	// Fast attack, slow release AGC so quiet YouTube and loud Spotify both look lively
	float targetPeak = rms * 2.5f;
	if (targetPeak > peakGain_)
		peakGain_ += (targetPeak - peakGain_) * clampf(dt * 8.0f, 0.0f, 1.0f);
	else
		peakGain_ += (targetPeak - peakGain_) * clampf(dt * 0.4f, 0.0f, 1.0f);
	if (peakGain_ < 0.03f) peakGain_ = 0.03f; // noise floor

	float normScale = (gain / peakGain_) * 0.55f;

	// Hann window + FFT
	const float TWO_PI_INV = 6.28318530717958647692f / 1023.0f;
	for (int i = 0; i < 1024; i++) {
		float win = 0.5f * (1.0f - cosf((float)i * TWO_PI_INV));
		re[i] *= win;
	}
	fft1024(re, im);

	// Convert FFT magnitudes to perceptual dB-like [0..1] scale
	float attack = clampf(dt * 28.0f, 0.0f, 1.0f);
	float release = clampf(dt * 8.5f, 0.0f, 1.0f);

	for (int i = 0; i < 512; i++) {
		float mag = sqrtf(re[i] * re[i] + im[i] * im[i]) * (2.0f / 1024.0f);
		// Slight high-frequency tilt compensation so treble stays visible
		float tilt = 1.0f + 2.5f * ((float)i / 512.0f);
		float scaled = mag * normScale * tilt * 6.0f;
		// Soft log compression
		float v = logf(1.0f + scaled * 4.0f) * 0.45f;
		v = clampf(v, 0.0f, 1.0f);

		float cur = smoothFft_[i];
		smoothFft_[i] = cur + (v - cur) * (v > cur ? attack : release);
		out.tex[0][i] = (unsigned char)(clampf(smoothFft_[i], 0.0f, 1.0f) * 255.0f + 0.5f);

		float wv = clampf(wave[i] * normScale * 0.85f + 0.5f, 0.0f, 1.0f);
		out.tex[1][i] = (unsigned char)(wv * 255.0f + 0.5f);
	}

	// Band averages using actual sample rate
	float binHz = (float)sampleRate / 1024.0f;
	int bassEnd = (int)(250.0f / binHz);
	int midEnd = (int)(2200.0f / binHz);
	int trebleEnd = (int)(12000.0f / binHz);
	if (bassEnd < 2) bassEnd = 2;
	if (midEnd <= bassEnd) midEnd = bassEnd + 4;
	if (trebleEnd > 511) trebleEnd = 511;

	float bass = 0.0f, mid = 0.0f, treble = 0.0f;
	for (int i = 1; i <= bassEnd; i++) bass += smoothFft_[i];
	bass /= (float)bassEnd;
	for (int i = bassEnd + 1; i <= midEnd; i++) mid += smoothFft_[i];
	mid /= (float)(midEnd - bassEnd);
	for (int i = midEnd + 1; i <= trebleEnd; i++) treble += smoothFft_[i];
	treble /= (float)(trebleEnd - midEnd);

	float energy = clampf(rms * normScale * 1.4f, 0.0f, 1.0f);

	// Asymmetric attack/release band smoothing (snappy hits, velvety release)
	float bandAtk = clampf(dt * 22.0f, 0.0f, 1.0f);
	float bandRel = clampf(dt * 5.5f, 0.0f, 1.0f);
	bassSmooth_ += (bass - bassSmooth_) * (bass > bassSmooth_ ? bandAtk : bandRel);
	midSmooth_ += (mid - midSmooth_) * (mid > midSmooth_ ? bandAtk : bandRel);
	trebleSmooth_ += (treble - trebleSmooth_) * (treble > trebleSmooth_ ? bandAtk : bandRel);
	energySmooth_ += (energy - energySmooth_) * (energy > energySmooth_ ? bandAtk : bandRel);

	// Beat pulse: triggers when instantaneous bass jumps above its rolling average
	avgBass_ += (bass - avgBass_) * clampf(dt * 2.2f, 0.0f, 1.0f);
	float flux = bass - avgBass_ * 1.18f;
	if (flux > 0.04f && bass > 0.12f) {
		float kick = clampf(flux * 3.5f, 0.0f, 1.0f);
		if (kick > beatValue_) beatValue_ = kick;
	}
	beatValue_ *= expf(-dt * 5.2f);

	// Monotonic audio-integrated clocks: surge forward smoothly on hits, never bounce backwards
	bassTime_ += dt * (0.28f + bassSmooth_ * 2.4f + beatValue_ * 1.6f);
	midTime_ += dt * (0.25f + midSmooth_ * 2.1f);
	trebleTime_ += dt * (0.25f + trebleSmooth_ * 2.2f);
	beatTime_ += dt * (0.15f + beatValue_ * 3.4f);

	out.bass = bassSmooth_;
	out.mid = midSmooth_;
	out.treble = trebleSmooth_;
	out.energy = energySmooth_;
	out.beat = beatValue_;
	out.bassTime = bassTime_;
	out.midTime = midTime_;
	out.trebleTime = trebleTime_;
	out.beatTime = beatTime_;
	out.active = InterlockedCompareExchange(&running_, 0, 0) != 0;
	out.excludingSelf = InterlockedCompareExchange(&usingProcessExclude_, 0, 0) != 0;
}
