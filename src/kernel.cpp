// kernel.cpp - Pyoko's main loop on the Pi 4
//
// Single core, no scheduler: the main loop renders FL_BLOCK-frame blocks of the engine (core/) into Circle's sound
// write queue whenever there is room, and the I2S DMA interrupt drains it. Rendering never runs in interrupt
// context, so the DSP can use the FPU / NEON freely. It boots into the Lofi hip hop scene; the serial port (115200)
// and two buttons play it. The mix goes through Beads and the SP-303 Vinyl Sim (core/fx/vinyl.cpp).
#include "kernel.h"
#include "engine.h"
#include "scenes.h"
#include "../esp32/pyoko_link.h"
#include <circle/util.h>
#include <circle/string.h>

static const char FromKernel[] = "pyoko";

// the sampler's memory, taken from the heap in Run() before the engine starts
static float *s_pSampleRAM = nullptr;
static int s_nSampleFrames = 0;
extern "C" float *pyoko_sample_ram (int *pFrames) { *pFrames = s_nSampleFrames; return s_pSampleRAM; }

static float Clamp (float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
static int ClampI (int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); }

static const char *const kSeqName[] = {"Euclid", "Marbles", "shift"};
static const char *const kStyleName[] = {"chords", "arp", "bass"};
static const char *const kProgName[] = {"Am F C G", "Fmaj9 Em9 Dm9 Cmaj9"};

CKernel::CKernel (void)
:	m_Timer (&m_Interrupt),
	m_CPUThrottle (CPUSpeedMaximum),
	m_Logger (m_Options.GetLogLevel (), &m_Timer),
	m_Sound (&m_Interrupt, SAMPLE_RATE, CHUNK_SIZE, FALSE, 0, 0,
		 CI2SSoundBaseDevice::DeviceModeTXOnly),
#if PIN_NEXT_PRESET
	m_NextPin (PIN_NEXT_PRESET, GPIOModeInputPullUp),
#endif
#if PIN_PLAY
	m_PlayPin (PIN_PLAY, GPIOModeInputPullUp),
#endif
	m_pSmpName ("demo break"),
#if DISPLAY_LINK
	m_SPI (PYOKO_LINK_HZ, 0, 0, 0),
	m_Handshake (PIN_HANDSHAKE, GPIOModeInputPullDown),
#endif
	m_nUiLast (0), m_nLinkLast (0), m_nLinkWait (0), m_nResyncAt (0),
	m_bPlaying (TRUE),
	m_nTrack (0),
	m_nLastBar (-1),
	m_nBusyTicks (0),
	m_nLedOffAt (0),
	m_nLastNext (HIGH), m_nLastPlay (HIGH),
	m_nNextDebounce (0), m_nPlayDebounce (0)
{
	m_ActLED.Blink (3);
}

CKernel::~CKernel (void)
{
}

boolean CKernel::Initialize (void)
{
	// flush denormals to zero: decaying filter tails would otherwise crawl
	u64 fpcr;
	asm volatile ("mrs %0, fpcr" : "=r" (fpcr));
	fpcr |= (1UL << 24);
	asm volatile ("msr fpcr, %0" : : "r" (fpcr));

	boolean bOK = m_Serial.Initialize (115200);
	if (bOK) bOK = m_Logger.Initialize (&m_Serial);
	if (bOK) bOK = m_Interrupt.Initialize ();
	if (bOK) bOK = m_Timer.Initialize ();
	return bOK;
}

TShutdownMode CKernel::Run (void)
{
	m_Logger.Write (FromKernel, LogNotice, "Pyoko, %u Hz: osc440 + sampler, sst-filters, Marbles, Tides, Beads, SP-303 Vinyl Sim",
			SAMPLE_RATE);

	{
		unsigned nFrames = SAMPLER_FRAMES;
		float *pRAM = nullptr;
		while (nFrames >= (1u << 18) && (pRAM = new float[nFrames]) == nullptr)
		{
			nFrames /= 2;			// not that much free: take what there is
		}
		if (pRAM == nullptr)
		{
			m_Logger.Write (FromKernel, LogError, "No memory for the sampler");
			nFrames = 0;
		}
		else
		{
			memset (pRAM, 0, nFrames * sizeof (float));
		}
		s_pSampleRAM = pRAM;
		s_nSampleFrames = (int) nFrames;
		m_Logger.Write (FromKernel, LogNotice, "Sampler: %u MB of RAM, %u s at %u Hz",
				nFrames * 4u >> 20, nFrames / SAMPLE_RATE, SAMPLE_RATE);
	}
	fl_init ((float) SAMPLE_RATE);
	Lofi ();

	if (!m_Sound.AllocateQueueFrames (QUEUE_FRAMES))
	{
		m_Logger.Write (FromKernel, LogPanic, "Cannot allocate sound queue");
	}
	m_Sound.SetWriteFormat (SoundFormatFloat32, 2);

	const unsigned nQueue = m_Sound.GetQueueSizeFrames ();
	FillQueue (nQueue);

	if (!m_Sound.Start ())
	{
		m_Logger.Write (FromKernel, LogPanic, "Cannot start I2S");
	}
	m_Logger.Write (FromKernel, LogNotice, "Audio running, queue %u frames", nQueue);
	PrintHelp ();
	PrintStatus ();
#if DISPLAY_LINK
	if (!m_SPI.Initialize ())
	{
		m_Logger.Write (FromKernel, LogError, "Cannot initialize SPI0 for the display");
	}
#endif
	pyoko_ui::Init (CTimer::GetClockTicks () / 1000);
	UiSettings ();

	unsigned nLastStatus = CTimer::GetClockTicks ();
	u64 nWindowStart = CTimer::GetClockTicks64 ();

	while (m_Sound.IsActive ())
	{
		unsigned nFree = nQueue - m_Sound.GetQueueFramesAvail ();
		if (nFree >= FL_BLOCK)
		{
			FillQueue (nFree);
		}

		// UART keys (polled; the logger also uses this UART for output)
		char Buf[8];
		int n = m_Serial.Read (Buf, sizeof Buf);
		for (int i = 0; i < n; i++)
		{
			HandleKey (Buf[i]);
		}

		PollButtons ();
		PollDisplay ();
		m_CPUThrottle.Update ();	// lowers the clock if the SoC gets too hot

		// the ACT LED flashes on every bar
		int nBar = fl_bar ();
		if (m_bPlaying && nBar != m_nLastBar)
		{
			m_nLastBar = nBar;
			m_ActLED.On ();
			m_nLedOffAt = CTimer::GetClockTicks () + 40000;
		}
		if (m_nLedOffAt && (int) (CTimer::GetClockTicks () - m_nLedOffAt) > 0)
		{
			m_ActLED.Off ();
			m_nLedOffAt = 0;
		}

		// CPU load report every 10 s
		unsigned nNow = CTimer::GetClockTicks ();
		if (nNow - nLastStatus > 10 * CLOCKHZ)
		{
			u64 nNow64 = CTimer::GetClockTicks64 ();
			unsigned nPermille = (unsigned) (m_nBusyTicks * 1000 / (nNow64 - nWindowStart));
			m_Logger.Write (FromKernel, LogNotice, "DSP load %u.%u%% of one core, %u MHz, %u C",
					nPermille / 10, nPermille % 10,
					m_CPUThrottle.GetClockRate () / 1000000,
					m_CPUThrottle.GetTemperature ());
			m_nBusyTicks = 0;
			nWindowStart = nNow64;
			nLastStatus = nNow;
		}
	}

	m_Logger.Write (FromKernel, LogError, "Sound device stopped");
	return ShutdownHalt;
}

void CKernel::FillQueue (unsigned nFrames)
{
	float Inter[FL_BLOCK * 2];

	while (nFrames >= (unsigned) FL_BLOCK)
	{
		if (m_bPlaying)
		{
			u64 t0 = CTimer::GetClockTicks64 ();
			fl_render ();
			m_nBusyTicks += CTimer::GetClockTicks64 () - t0;
			const float *L = fl_left (), *R = fl_right ();
			for (int i = 0; i < FL_BLOCK; i++)
			{
				Inter[2 * i] = L[i];
				Inter[2 * i + 1] = R[i];
			}
		}
		else
		{
			memset (Inter, 0, sizeof Inter);	// paused: the clock stops with the sound
		}
		if (m_Sound.Write (Inter, sizeof Inter) != (int) sizeof Inter)
		{
			m_Logger.Write (FromKernel, LogWarning, "Queue overflow");
		}
		nFrames -= FL_BLOCK;
	}
}

// ---------------------------------------------------------------- what the keys change, sent to the engine

void CKernel::Lofi (void)
{
	pyoko_scene_lofi ();
	// the scene's settings (core/scenes.cpp), as the keys start from
	m_fBpm = 78.f; m_nSwing = 62;
	m_nPreset = pyoko_preset_find ("bedroom_pop", "e-piano");
	m_nProg = 1; m_nStyle = 0; m_nOctave = 0;
	m_Track[0] = {0, 16, 3, 0, {17, 4}, {100.f, 86.f}, {0.1f, 0.12f}, FALSE};
	m_Track[1] = {0, 16, 16, 0, {17, 4}, {135.f, 135.f}, {0.f, 0.f}, FALSE};
	m_fSmpPitch = -3.f; m_bSmpOn = TRUE; m_bBeads = FALSE;
	m_bVinyl = TRUE; m_bVinRecon = FALSE; m_nVinComp = 64; m_nVinNoise = 48; m_nVinWow = 40; m_fVinIn = m_fVinOut = -6.f;
}

void CKernel::SendSeq (int nTrack)
{
	const TTrack &T = m_Track[nTrack];
	if (nTrack == 0)
		fl_wave_cfg (0, (float) (T.nSeq == 0 ? m_nStyle : T.nSeq == 1 ? 4 : 3));	// the engine's wave modes
	else
		fl_smp_set (20, (float) T.nSeq);
}

void CKernel::SendPattern (int nTrack)
{
	const TTrack &T = m_Track[nTrack];
	if (nTrack == 0)
		fl_wave_euclid (T.nSteps, T.nHits, T.nRot);
	else
	{
		fl_smp_set (11, (float) T.nSteps); fl_smp_set (12, (float) T.nHits); fl_smp_set (13, (float) T.nRot);
	}
}

void CKernel::SendFilters (int nTrack)
{
	const TTrack &T = m_Track[nTrack];
	if (nTrack == 0)
	{
		fl_wave_set (20, (float) T.nModel[0]); fl_wave_set (21, (float) T.nModel[1]);
		fl_wave_set (2, T.fCut[0]); fl_wave_set (7, T.fCut[1]);
		fl_wave_set (3, T.fRes[0]); fl_wave_set (8, T.fRes[1]);
		fl_wave_set (12, T.bParallel ? 1.f : 0.f);
	}
	else
	{
		fl_smp_set (21, (float) T.nModel[0]); fl_smp_set (22, (float) T.nModel[1]);
		fl_smp_set (23, T.fCut[0]); fl_smp_set (24, T.fCut[1]);
		fl_smp_set (25, T.fRes[0]); fl_smp_set (26, T.fRes[1]);
		fl_smp_set (27, T.bParallel ? 1.f : 0.f);
	}
}

void CKernel::PollButtons (void)
{
	unsigned nNow = CTimer::GetClockTicks ();
#if PIN_NEXT_PRESET
	unsigned v = m_NextPin.Read ();
	if (v != m_nLastNext && (int) (nNow - m_nNextDebounce) > 0)
	{
		m_nLastNext = v;
		m_nNextDebounce = nNow + 30000;		// 30 ms
		if (v == LOW)
		{
			HandleKey ('n');
		}
	}
#endif
#if PIN_PLAY
	unsigned h = m_PlayPin.Read ();
	if (h != m_nLastPlay && (int) (nNow - m_nPlayDebounce) > 0)
	{
		m_nLastPlay = h;
		m_nPlayDebounce = nNow + 30000;
		if (h == LOW)
		{
			HandleKey (' ');
		}
	}
#endif
}

void CKernel::HandleKey (char c)
{
	TTrack &T = m_Track[m_nTrack];
	const int nModels = fl_num_filters ();

	switch (c)
	{
	case ' ': m_bPlaying = !m_bPlaying; m_Logger.Write (FromKernel, LogNotice, m_bPlaying ? "Play" : "Pause"); return;
	case 'L': Lofi (); break;
	case 't': m_fBpm = Clamp (m_fBpm - 2.f, 40.f, 240.f); fl_set (4, m_fBpm); break;
	case 'T': m_fBpm = Clamp (m_fBpm + 2.f, 40.f, 240.f); fl_set (4, m_fBpm); break;
	case 's': case 'S':
		m_nSwing = ClampI (m_nSwing + (c == 'S' ? 2 : -2), 50, 70);
		fl_set (7, (float) (m_nSwing - 50) / 50.f);
		break;
	case '1': case '2': m_nTrack = c - '1'; break;

	// the edited track: its sequencer, Euclidean pattern and VCF
	case 'q': T.nSeq = (T.nSeq + 1) % 3; SendSeq (m_nTrack); break;
	case 'z': case 'x': case ',': case '.': case 'v': case 'b':
		if (c == 'z') T.nHits--;
		if (c == 'x') T.nHits++;
		if (c == ',') T.nSteps--;
		if (c == '.') T.nSteps++;
		if (c == 'v') T.nRot--;
		if (c == 'b') T.nRot++;
		T.nSteps = ClampI (T.nSteps, 1, 16);
		T.nHits = ClampI (T.nHits, 0, T.nSteps);
		T.nRot = (T.nRot % T.nSteps + T.nSteps) % T.nSteps;
		SendPattern (m_nTrack);
		break;
	case '[': case ']': T.nModel[0] = (T.nModel[0] + (c == ']' ? 1 : nModels - 1)) % nModels; SendFilters (m_nTrack); break;
	case '{': case '}': T.nModel[1] = (T.nModel[1] + (c == '}' ? 1 : nModels - 1)) % nModels; SendFilters (m_nTrack); break;
	case 'f': case 'F': T.fCut[0] = Clamp (T.fCut[0] + (c == 'F' ? 3.f : -3.f), 20.f, 135.f); SendFilters (m_nTrack); break;
	case 'g': case 'G': T.fCut[1] = Clamp (T.fCut[1] + (c == 'G' ? 3.f : -3.f), 20.f, 135.f); SendFilters (m_nTrack); break;
	case 'e': case 'E': T.fRes[0] = Clamp (T.fRes[0] + (c == 'E' ? 0.05f : -0.05f), 0.f, 1.f); SendFilters (m_nTrack); break;
	case 'r': case 'R': T.fRes[1] = Clamp (T.fRes[1] + (c == 'R' ? 0.05f : -0.05f), 0.f, 1.f); SendFilters (m_nTrack); break;
	case 'p': T.bParallel = !T.bParallel; SendFilters (m_nTrack); break;

	// track 1, osc440
	case 'n': case 'N':
		m_nPreset = (m_nPreset + (c == 'n' ? 1 : pyoko_preset_count () - 1)) % pyoko_preset_count ();
		pyoko_load_preset (m_nPreset);
		SendFilters (0);		// the preset resets the voice; keep its VCF as set here
		break;
	case 'c': m_nProg ^= 1; fl_wave_cfg (5, (float) m_nProg); break;
	case 'y': m_nStyle = (m_nStyle + 1) % 3; SendSeq (0); break;
	case 'o': case 'O': m_nOctave = ClampI (m_nOctave + (c == 'O' ? 1 : -1), -2, 2); fl_wave_cfg (1, (float) m_nOctave); break;

	// track 2, the sampler
	case 'k': fl_smp_demo (); break;
	case 'w': fl_smp_arm (2); m_pSmpName = "resampled"; pyoko_ui::Show (ScreenSampler, CTimer::GetClockTicks () / 1000);
		UiSettings (); m_Logger.Write (FromKernel, LogNotice, "Resample armed: 2 bars from the next downbeat"); return;
	case 'j': case 'J': m_fSmpPitch = Clamp (m_fSmpPitch + (c == 'J' ? 1.f : -1.f), -24.f, 24.f); fl_smp_set (2, m_fSmpPitch); break;
	case 'm': m_bSmpOn = !m_bSmpOn; fl_smp_set (10, m_bSmpOn ? 1.f : 0.f); break;

	// FX
	case 'B': m_bBeads = !m_bBeads; fl_mod_set (3, 0, m_bBeads ? 1.f : 0.f); break;
	case 'V': m_bVinyl = !m_bVinyl; fl_vin_set (0, m_bVinyl ? 1.f : 0.f); break;
	case 'C': m_bVinRecon = !m_bVinRecon; fl_vin_set (6, m_bVinRecon ? 1.f : 0.f); break;
	case 'h': case 'H': m_nVinComp = ClampI (m_nVinComp + (c == 'H' ? 8 : -8), 0, 127); fl_vin_set (1, (float) m_nVinComp); break;
	case 'u': case 'U': m_nVinNoise = ClampI (m_nVinNoise + (c == 'U' ? 8 : -8), 0, 127); fl_vin_set (2, (float) m_nVinNoise); break;
	case 'd': case 'D': m_nVinWow = ClampI (m_nVinWow + (c == 'D' ? 8 : -8), 0, 127); fl_vin_set (3, (float) m_nVinWow); break;
	case '(': case ')': m_fVinIn = Clamp (m_fVinIn + (c == ')' ? 1.f : -1.f), -12.f, 18.f); fl_vin_set (4, m_fVinIn); break;
	case '-': case '=': m_fVinOut = Clamp (m_fVinOut + (c == '=' ? 1.f : -1.f), -24.f, 12.f); fl_vin_set (5, m_fVinOut); break;

	case '\t': pyoko_ui::Next (1, CTimer::GetClockTicks () / 1000); UiSettings (); return;
	case '?': PrintHelp (); return;
	case 'i': break;
	default: return;
	}
	// the display shows what the key changed
	unsigned nMs = CTimer::GetClockTicks () / 1000;
	if (c == '\0') {}
	else if (strchr ("[]{}fFgGeErRp", c)) pyoko_ui::Show (ScreenFilter, nMs);
	else if (strchr ("qzx,.vbncyoO12", c)) pyoko_ui::Show (m_nTrack ? ScreenSampler : ScreenSeq, nMs);
	else if (strchr ("kwjJm", c)) pyoko_ui::Show (ScreenSampler, nMs);
	else if (strchr ("VChHuUdD()-=", c)) pyoko_ui::Show (ScreenVinyl, nMs);
	else if (c == 'B') pyoko_ui::Show (ScreenFx, nMs);
	if (c == 'k') m_pSmpName = "demo break";
	UiSettings ();
	PrintStatus ();
}

void CKernel::UiState (TUiState &S)
{
	S.bPlaying = m_bPlaying; S.fBpm = m_fBpm; S.nSwing = m_nSwing; S.nTrack = m_nTrack;
	for (int t = 0; t < 2; t++)
	{
		const TTrack &T = m_Track[t];
		S.Track[t] = {T.nSeq, T.nSteps, T.nHits, T.nRot, {T.nModel[0], T.nModel[1]}, {T.fCut[0], T.fCut[1]},
			      {T.fRes[0], T.fRes[1]}, T.bParallel ? true : false};
	}
	S.nPreset = m_nPreset; S.nProg = m_nProg; S.nStyle = m_nStyle; S.nOctave = m_nOctave;
	S.nGate10 = 60; S.nVolume10 = 60;		// the lofi scene's gate 6.0 and volume +6 dB (no keys)
	S.fSmpPitch = m_fSmpPitch; S.bSmpOn = m_bSmpOn; S.pSmpName = m_pSmpName;
	S.bBeads = m_bBeads; S.bVinyl = m_bVinyl; S.bVinRecon = m_bVinRecon;
	S.nVinComp = m_nVinComp; S.nVinNoise = m_nVinNoise; S.nVinWow = m_nVinWow;
	S.fVinIn = m_fVinIn; S.fVinOut = m_fVinOut;
}

void CKernel::UiSettings (void)
{
	TUiState S;
	UiState (S);
	pyoko_ui::Settings (S, CTimer::GetClockTicks () / 1000);
}

// the display: a frame every 1 / DISPLAY_FPS s, its changed rows sent one packet per call (1.2 ms each), so the
// audio queue is topped up between packets. A packet goes only while the ESP32 holds HANDSHAKE high; with no
// display (or a stuck one) the frame is dropped after 300 ms and the next goes whole.
void CKernel::PollDisplay (void)
{
	unsigned nNow = CTimer::GetClockTicks ();
	if (nNow - m_nUiLast >= CLOCKHZ / DISPLAY_FPS)
	{
		m_nUiLast = nNow;
		TUiState S;
		UiState (S);
		pyoko_ui::Live (S, nNow / 1000);
		bool bDrawn = pyoko_ui::Frame (nNow / 1000);
#if DISPLAY_LINK
		if (nNow - m_nResyncAt > 5 * CLOCKHZ && !pyoko_ui::LinkBusy ())
		{
			pyoko_ui::LinkResync ();		// a display plugged in or reset late catches up
			m_nResyncAt = nNow;
		}
		if (bDrawn && !pyoko_ui::LinkBusy ())
		{
			pyoko_ui::LinkFrame ();
			m_nLinkWait = nNow;
		}
#else
		(void) bDrawn;
#endif
	}
#if DISPLAY_LINK
	if (!pyoko_ui::LinkBusy ())
	{
		return;
	}
	// HANDSHAKE high, and 50 us since the last packet: the ESP32 has dropped it for that one by then
	if (m_Handshake.Read () == HIGH && nNow - m_nLinkLast > 50)
	{
		static u8 Packet[PYOKO_LINK_PACKET];
		pyoko_ui::LinkNext (Packet);
		m_SPI.Write (0, Packet, sizeof Packet);
		m_nLinkLast = m_nLinkWait = CTimer::GetClockTicks ();
	}
	else if (nNow - m_nLinkWait > CLOCKHZ * 3 / 10)
	{
		pyoko_ui::LinkResync ();
		m_nLinkWait = nNow;
	}
#endif
}

void CKernel::PrintStatus (void)
{
	m_Logger.Write (FromKernel, LogNotice, "%s %.0f BPM, swing %d%% | editing track %d",
			m_bPlaying ? "playing" : "paused", (double) m_fBpm, m_nSwing, m_nTrack + 1);
	for (int t = 0; t < 2; t++)
	{
		const TTrack &T = m_Track[t];
		CString Src;
		if (t == 0)
			Src.Format ("osc440 %s / %s, %s, %s, oct %d", pyoko_preset_group (m_nPreset), pyoko_preset_name (m_nPreset),
				    kProgName[m_nProg], kStyleName[m_nStyle], m_nOctave);
		else
			Src.Format ("sampler %s, pitch %.0f st", m_bSmpOn ? "on" : "muted", (double) m_fSmpPitch);
		m_Logger.Write (FromKernel, LogNotice, "%c %d: %s | %s E(%d,%d)+%d", t == m_nTrack ? '>' : ' ', t + 1,
				(const char *) Src, kSeqName[T.nSeq], T.nHits, T.nSteps, T.nRot);
		m_Logger.Write (FromKernel, LogNotice, "     VCF %s: 1 %s %.0f res %.2f, 2 %s %.0f res %.2f",
				T.bParallel ? "parallel" : "series", fl_filter_name (T.nModel[0]), (double) T.fCut[0], (double) T.fRes[0],
				fl_filter_name (T.nModel[1]), (double) T.fCut[1], (double) T.fRes[1]);
	}
	m_Logger.Write (FromKernel, LogNotice, "  FX: Beads %s | Vinyl Sim %s, comp %d (%s), noise %d, wow %d, in %.0f dB, out %.0f dB",
			m_bBeads ? "on" : "off", m_bVinyl ? "on" : "off", m_nVinComp, m_bVinRecon ? "reconstructed" : "firmware",
			m_nVinNoise, m_nVinWow, (double) m_fVinIn, (double) m_fVinOut);
}

void CKernel::PrintHelp (void)
{
	m_Logger.Write (FromKernel, LogNotice,
		"Keys: space play/pause, L lofi scene, t/T tempo, s/S swing, 1/2 edit track, i status, ? help");
	m_Logger.Write (FromKernel, LogNotice,
		"Track: q sequencer (Euclid/Marbles/shift), z/x hits, ,/. steps, v/b rotate, [ ] filter 1 model, { } filter 2 model, "
		"f/F g/G cutoffs, e/E r/R resonances, p series/parallel");
	m_Logger.Write (FromKernel, LogNotice,
		"Osc: n/N preset, c chords, y chords/arp/bass, o/O octave | Sampler: k demo break, w resample 2 bars, j/J pitch, "
		"m mute");
	m_Logger.Write (FromKernel, LogNotice,
		"Display: Tab next screen (SEQ, FILTER, FX, VINYL)");
	m_Logger.Write (FromKernel, LogNotice,
		"FX: B Beads on/off | V Vinyl Sim on/off, h/H comp, u/U noise, d/D wow, ( ) input dB, - = output dB, "
		"C compressor firmware/reconstructed");
}
