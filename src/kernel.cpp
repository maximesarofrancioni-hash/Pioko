// kernel.cpp - Pyoko's main loop on the Pi 4
//
// Single core, no scheduler: the main loop renders FL_BLOCK-frame blocks of the engine (core/) into Circle's sound
// write queue whenever there is room, and the I2S DMA interrupt drains it. Rendering never runs in interrupt
// context, so the DSP can use the FPU / NEON freely. It boots into the Lofi hip hop scene; the serial port (115200)
// and two buttons play it. The mix goes through Beads and the SP-303 Vinyl Sim (core/fx/vinyl.cpp).
#include "kernel.h"
#include "engine.h"
#include "scenes.h"
#include "project.h"
#include "wavload.h"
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
static const char *const kTrackName[] = {"osc440", "sampler", "drums", "sampler 2", "osc440 2", "bass", "modal", "beads", "drums 2", "bass 2"};
static const char *const kMachName[] = {"none", "osc440", "sampler", "drums", "bass", "modal", "beads"};
static const char *const kInsName[] = {"off", "drive", "bit crusher", "filter", "chorus", "compressor"};
static const char *const kBeadsSrc[] = {"the mix", "track 1", "track 2", "track 3", "track 4", "track 5", "track 6", "track 7", "external"};
static const char *const kBeadsSeed[] = {"density", "osc notes", "16ths", "its lane"};
static const char *const kVoiceName[] = {"kick", "snare", "closed hat", "open hat"};
static const char *const kPatternName[] = {"root", "octaves", "root-fifth", "arp"};
// a message on the display (screens.cpp): the font has letters, digits and . - / % + : only
static void Msg (const char *pTitle, const char *pLine, const char *pSub, int nIndex = 0, int nCount = 0)
{
	pyoko_ui::Message (pTitle, pLine, pSub, nIndex, nCount, CTimer::GetClockTicks () / 1000);
}

static const char *const kKeysPattern[] = {"root", "up", "up-down", "random"};		// a sampler in KEYS: the chord
static bool SmpKeys (int t) { fl_smp_sel (t == 3); bool k = fl_smp_get (6) > 1.5f; fl_smp_sel (0); return k; }	// track t's sampler in KEYS
static const char *const kModalPattern[] = {"root", "up", "up-down", "random"};
static const char *const kModalModel[] = {"modal", "string", "strings"};
// track 7's exciters (k): bow, blow, strike levels and contour
static const float kExciter[4][4] = {{0.f, 0.f, 0.85f, 0.15f}, {0.7f, 0.f, 0.15f, 0.8f}, {0.f, 0.7f, 0.f, 0.7f}, {0.5f, 0.f, 0.6f, 0.5f}};
static const char *const kExciterName[4] = {"strike", "bow", "blow", "bow + strike"};

CKernel::CKernel (void)
:	m_Timer (&m_Interrupt),
	m_CPUThrottle (CPUSpeedMaximum),
	m_Logger (m_Options.GetLogLevel (), &m_Timer),
	m_EMMC (&m_Interrupt, &m_Timer, &m_ActLED),
	m_USBHCI (&m_Interrupt, &m_Timer, TRUE),	// plug and play: MIDI devices come and go
	m_bUSB (FALSE),
	m_bSD (FALSE),
	m_nProject (1),
	m_nSample (-1),
	m_Sound (&m_Interrupt, SAMPLE_RATE, CHUNK_SIZE, FALSE, 0, 0,
		 CI2SSoundBaseDevice::DeviceModeTXOnly),
#if PIN_NEXT_PRESET
	m_NextPin (PIN_NEXT_PRESET, GPIOModeInputPullUp),
#endif
#if PIN_PLAY
	m_PlayPin (PIN_PLAY, GPIOModeInputPullUp),
#endif
#if DISPLAY_LINK
	m_SPI (PYOKO_LINK_HZ, 0, 0, 0),
	m_Handshake (PIN_HANDSHAKE, GPIOModeInputPullDown),
#endif
	m_nUiLast (0), m_nLinkLast (0), m_nLinkWait (0), m_nResyncAt (0),
	m_bPlaying (TRUE),
	m_nSlot (1),
	m_nTrack (0),
	m_nFxFocus (0),
	m_nStep (0),
	m_nFxTarget (0),
	m_nDrumVoice (0),
	m_nExciter (0),
	m_nScene (0),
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
	if (bOK)			// the SD card for projects: without it Pyoko plays on, it just cannot save
	{
		m_bSD = m_EMMC.Initialize () && f_mount (&m_FileSystem, "SD:", 1) == FR_OK;
		m_Logger.Write (FromKernel, m_bSD ? LogNotice : LogWarning, m_bSD ? "SD card mounted: projects in SD:/pyoko"
				: "No SD card mounted: projects cannot be saved");
		m_bUSB = m_USBHCI.Initialize ();
		if (!m_bUSB) m_Logger.Write (FromKernel, LogWarning, "No USB: MIDI keyboards cannot be used");
	}
	return bOK;
}

// ---- the cores: core 0 starts a block (s_nBlock); cores 1 and 2 each render their job (osc440 A, B) and say so
// (s_nDone); core 3 runs the master (the sends, the limit, the Vinyl Sim) of the block before; core 0 renders the
// third job meanwhile, waits for 1 and 2, mixes, waits for 3 - whose block is then the output, one block late. Load-acquire / store-release only; a core waiting
// sleeps (wfe) until the other signals (sev), so the idle cores do not heat the SoC.
static volatile unsigned s_nBlock = 0, s_nDone[4] = {0, 0, 0, 0};
static volatile int s_nMaster = -1;		// the block core 3 runs the master of (-1: none yet)
static bool s_bCores = false;

void CPyokoCores::Run (unsigned nCore)
{
	if (nCore < 1 || nCore > 3) return;
	unsigned nSeen = 0;		// the blocks count up from 0: a core that enters Run late still takes block 1
	for (;;)
	{
		unsigned n;
		while ((n = __atomic_load_n (&s_nBlock, __ATOMIC_ACQUIRE)) == nSeen) asm volatile ("wfe");
		nSeen = n;
		if (nCore < 3) fl_render_job ((int) nCore - 1);	// core 1: osc440 A, core 2: osc440 B
		else
		{
			const int k = __atomic_load_n (&s_nMaster, __ATOMIC_ACQUIRE);
			if (k >= 0) fl_render_master (k);	// core 3: the master, one block behind
		}
		__atomic_store_n (&s_nDone[nCore], n, __ATOMIC_RELEASE);
		asm volatile ("dsb ish; sev");
	}
}

// ---- MIDI in from USB: the driver calls MIDIPacket from an interrupt, which only queues the bytes; each block takes
// them (core/engine.cpp's fl_midi_byte) before it renders, so a note lands within a block of its arrival
static volatile u8 s_MidiQ[2048];
static volatile unsigned s_nMidiIn = 0, s_nMidiOut = 0;
static CUSBMIDIDevice *s_pMIDI = 0;
static volatile boolean s_bMidiPanic = FALSE;		// a device went away: its held notes off, at the next block

void CKernel::MIDIPacket (unsigned nCable, u8 *pPacket, unsigned nLength)
{
	for (unsigned i = 0; i < nLength; i++)
	{
		const unsigned n = s_nMidiIn;
		if (n - s_nMidiOut >= sizeof s_MidiQ) return;	// full: dropped
		s_MidiQ[n % sizeof s_MidiQ] = pPacket[i];
		asm volatile ("dmb ish" ::: "memory");
		s_nMidiIn = n + 1;
	}
}

void CKernel::MIDIRemoved (CDevice *pDevice, void *pContext)
{
	if ((CDevice *) s_pMIDI == pDevice) s_pMIDI = 0;
	s_bMidiPanic = TRUE;
}

void CKernel::PollMIDI (void)
{
	if (!m_bUSB || !m_USBHCI.UpdatePlugAndPlay () || s_pMIDI) return;
	s_pMIDI = (CUSBMIDIDevice *) CDeviceNameService::Get ()->GetDevice ("umidi1", FALSE);
	if (!s_pMIDI) return;
	s_pMIDI->RegisterRemovedHandler (MIDIRemoved);
	s_pMIDI->RegisterPacketHandler (MIDIPacket);
	Msg ("MIDI", "Connected", fl_midi_get (2) > 0.5f ? "Channel n plays track n" : "Plays the track being edited");
	m_Logger.Write (FromKernel, LogNotice, "USB MIDI device: notes play %s%s", fl_midi_get (2) > 0.5f ? "track n on channel n" : "the track being edited",
			fl_midi_get (1) > 0.5f ? ", following its clock" : "");
}

void CKernel::Render (void)
{
	if (s_bMidiPanic) { s_bMidiPanic = FALSE; fl_midi_set (5, 1.f); }
	while (s_nMidiOut != s_nMidiIn)
	{
		asm volatile ("dmb ish" ::: "memory");
		fl_midi_byte (s_MidiQ[s_nMidiOut % sizeof s_MidiQ]);
		s_nMidiOut = s_nMidiOut + 1;
	}
	if (!s_bCores) { fl_render (); return; }
	fl_render_begin ();
	const unsigned n = s_nBlock + 1;
	__atomic_store_n (&s_nBlock, n, __ATOMIC_RELEASE);
	asm volatile ("dsb ish; sev");
	fl_render_job (2);				// the drums, the basses, the modal voice
	while (__atomic_load_n (&s_nDone[1], __ATOMIC_ACQUIRE) != n || __atomic_load_n (&s_nDone[2], __ATOMIC_ACQUIRE) != n)
		asm volatile ("wfe");
	fl_render_end ();
	while (__atomic_load_n (&s_nDone[3], __ATOMIC_ACQUIRE) != n)
		asm volatile ("wfe");
	__atomic_store_n (&s_nMaster, fl_render_last (), __ATOMIC_RELEASE);	// for core 3, with the next block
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
	Scene (0);
	s_bCores = m_Cores.Initialize ();
	m_Logger.Write (FromKernel, LogNotice, s_bCores ? "Rendering on the four cores: osc440 A on 1, B on 2, the master on 3"
							: "Rendering on core 0 only");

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
		PollMIDI ();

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
			m_Logger.Write (FromKernel, LogNotice, "DSP load %u.%u%% (the longest core's share of real time), %u MHz, %u C",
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
			Render ();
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

void CKernel::AfterLoad (void)
{
	SelectSlot (m_nSlot);
	for (int l = 0; l < 2; l++)
	{
		fl_wave_sel (l);
		int m = (int) fl_wave_cfg_get (0);
		m_nStyle[l] = m < 3 ? m : 0;
	}
	fl_wave_sel (0);
}

// ---- projects: eight slots on the SD card, SD:/pyoko/project1.pyk .. project8.pyk, the same files the page saves
// and opens. Saving and loading run between audio blocks: a project with long samples pauses the sound meanwhile.
static void CopyName (char *pDest, const char *pSrc)
{
	int i = 0;
	for (; pSrc && pSrc[i] && i < 31; i++) pDest[i] = pSrc[i];
	for (; i < 32; i++) pDest[i] = 0;
}

// ---- samples from the SD card: the WAVs in SD:/samples (any rate, depth and channel count: core/wavload.h)
enum { kMaxSamples = 256, kNameMax = 72 };
static char s_Samples[kMaxSamples][kNameMax];
static int s_nSamples = 0;
static u8 s_ReadBuf[65536];

static bool IsWav (const char *p)
{
	int n = 0;
	while (p[n]) n++;
	return n > 4 && p[n - 4] == '.' && (p[n - 3] | 32) == 'w' && (p[n - 2] | 32) == 'a' && (p[n - 1] | 32) == 'v';
}

int CKernel::ScanSamples (void)
{
	s_nSamples = 0;
	if (!m_bSD) return 0;
	DIR Dir;
	FILINFO Info;
	for (FRESULT r = f_findfirst (&Dir, &Info, "SD:/samples", "*"); r == FR_OK && Info.fname[0]; r = f_findnext (&Dir, &Info))
	{
		if ((Info.fattrib & (AM_DIR | AM_HID | AM_SYS)) || Info.fname[0] == '.' || !IsWav (Info.fname)) continue;
		int n = 0;
		while (Info.fname[n]) n++;
		if (n >= kNameMax || s_nSamples >= kMaxSamples) continue;
		// insert in order, ignoring case
		int at = s_nSamples;
		while (at > 0 && strcasecmp (s_Samples[at - 1], Info.fname) > 0) { memcpy (s_Samples[at], s_Samples[at - 1], kNameMax); at--; }
		memcpy (s_Samples[at], Info.fname, (size_t) n + 1);
		s_nSamples++;
	}
	f_closedir (&Dir);
	return s_nSamples;
}

void CKernel::SampleBrowse (int nDir)
{
	if (!m_bSD) { m_Logger.Write (FromKernel, LogWarning, "No SD card: no samples"); Msg ("SD card", "None", "Samples come from one"); return; }
	const char *pWas = m_nSample >= 0 && m_nSample < s_nSamples ? s_Samples[m_nSample] : 0;
	char Was[kNameMax] = "";
	if (pWas) memcpy (Was, pWas, kNameMax);
	if (ScanSamples () == 0)
	{
		m_nSample = -1;
		m_Logger.Write (FromKernel, LogWarning, "No WAV files in SD:/samples");
		Msg ("Samples", "None", "Put WAV files in samples");
		return;
	}
	int i = -1;				// where the one shown is now (the card may have changed)
	for (int k = 0; Was[0] && k < s_nSamples; k++) if (!strcasecmp (s_Samples[k], Was)) { i = k; break; }
	m_nSample = i < 0 ? (nDir > 0 ? 0 : s_nSamples - 1) : ((i + nDir) % s_nSamples + s_nSamples) % s_nSamples;
	m_Logger.Write (FromKernel, LogNotice, "Sample %d / %d: %s  (& loads it into the track's sampler)", m_nSample + 1, s_nSamples,
			s_Samples[m_nSample]);
	CString Title; Title.Format ("Sample %d / %d", m_nSample + 1, s_nSamples);
	Msg (Title, s_Samples[m_nSample], "Ready to load", m_nSample, s_nSamples);
}

void CKernel::SampleLoad (void)
{
	const int t = m_nTrack;
	if (t != 1 && t != 3) { m_Logger.Write (FromKernel, LogWarning, "This track does not play a sampler"); Msg ("Sample", "Not here", "This track has no sampler"); return; }
	if (m_nSample < 0 || m_nSample >= s_nSamples) { m_Logger.Write (FromKernel, LogWarning, "Pick a sample first: %% / ^"); Msg ("Sample", "None picked", "Browse the card first"); return; }
	CString Path;
	Path.Format ("SD:/samples/%s", s_Samples[m_nSample]);
	FIL File;
	if (f_open (&File, Path, FA_READ | FA_OPEN_EXISTING) != FR_OK)
	{
		m_Logger.Write (FromKernel, LogWarning, "Cannot open %s", (const char *) Path);
		return;
	}
	const int j = t == 3 ? 1 : 0;
	const unsigned nStart = CTimer::GetClockTicks ();
	// first its header only (into no memory): a file it cannot read leaves the sample playing as it was
	UINT nRead = 0;
	boolean bOK = f_read (&File, s_ReadBuf, sizeof s_ReadBuf, &nRead) == FR_OK;
	pyoko_wav_begin (0, 0, (float) SAMPLE_RATE);
	if (bOK && !pyoko_wav_feed (s_ReadBuf, (int) nRead))
	{
		f_close (&File);
		m_Logger.Write (FromKernel, LogWarning, "%s: %s", s_Samples[m_nSample], pyoko_wav_error ());
		Msg ("Cannot load", s_Samples[m_nSample], pyoko_wav_error ());
		return;
	}
	fl_smp_sel (j);
	fl_smp_loaded (0);			// its voices stop while the memory is written
	pyoko_wav_begin (fl_smp_ram (), fl_smp_cap (), (float) SAMPLE_RATE);
	f_lseek (&File, 0);
	while (bOK)
	{
		if (f_read (&File, s_ReadBuf, sizeof s_ReadBuf, &nRead) != FR_OK) { bOK = FALSE; break; }
		if (nRead == 0 || !pyoko_wav_feed (s_ReadBuf, (int) nRead)) break;
	}
	f_close (&File);
	const int nFrames = pyoko_wav_end ();
	int nRate, nCh, nBits, nSrc, bCut;
	pyoko_wav_info (&nRate, &nCh, &nBits, &nSrc, &bCut);
	if (nFrames > 0)
	{
		fl_smp_loaded (nFrames);
		fl_smp_set (0, 0.f); fl_smp_set (1, 1.f);	// the whole sample
		// its name: the file's, without .wav
		int n = 0;
		for (; s_Samples[m_nSample][n] && n < 31; n++) m_SmpName[j][n] = s_Samples[m_nSample][n];
		if (n >= 4 && m_SmpName[j][n - 4] == '.') n -= 4;
		m_SmpName[j][n] = 0;
		m_pSmpName[j] = m_SmpName[j];
	}
	fl_smp_sel (0);
	if (nFrames > 0)
		m_Logger.Write (FromKernel, bOK ? LogNotice : LogWarning, "Track %d's sampler: %s, %d Hz %d-bit %s, %u.%02u s in %u ms%s%s",
				t + 1, m_pSmpName[j], nRate, nBits, nCh == 1 ? "mono" : nCh == 2 ? "stereo (mixed to mono)" : "(mixed to mono)",
				nFrames / SAMPLE_RATE, nFrames % SAMPLE_RATE * 100 / SAMPLE_RATE, (CTimer::GetClockTicks () - nStart) / 1000,
				bCut ? " - cut short: the sampler's memory is full" : "", bOK ? "" : " - the card could not be read to the end");
	else
		m_Logger.Write (FromKernel, LogWarning, "%s: %s", s_Samples[m_nSample], pyoko_wav_error ());
	if (nFrames > 0)
	{
		CString Title, Sub;
		Title.Format ("Track %d sampler", m_nSlot);
		Sub.Format ("%u.%02u s from %d kHz%s", nFrames / SAMPLE_RATE, nFrames % SAMPLE_RATE * 100 / SAMPLE_RATE, nRate / 1000,
			    bCut ? " - cut short" : !bOK ? " - card error" : "");
		Msg (Title, m_pSmpName[j], Sub);
	}
	else Msg ("Cannot load", s_Samples[m_nSample], pyoko_wav_error ());
}

void CKernel::ProjectSave (void)
{
	if (!m_bSD) { m_Logger.Write (FromKernel, LogWarning, "No SD card: cannot save"); Msg ("SD card", "None", "Projects need one"); return; }
	f_mkdir ("SD:/pyoko");			// (FR_EXIST when it is there)
	CString Path;
	Path.Format ("SD:/pyoko/project%d.pyk", m_nProject);
	FIL File;
	CString Title;
	Title.Format ("Project %d", m_nProject);
	if (f_open (&File, Path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
	{
		m_Logger.Write (FromKernel, LogWarning, "Cannot write %s", (const char *) Path);
		Msg (Title, "Not saved", "The card cannot be written", m_nProject - 1, 8);
		return;
	}
	CString Name;
	Name.Format ("Project %d", m_nProject);
	CopyName (pyoko_proj_name (0), Name);
	CopyName (pyoko_proj_name (1), m_pSmpName[0]);
	CopyName (pyoko_proj_name (2), m_pSmpName[1]);
	const unsigned nStart = CTimer::GetClockTicks ();
	pyoko_proj_save_begin ();
	unsigned nTotal = 0;
	boolean bOK = TRUE;
	for (int n; bOK && (n = pyoko_proj_save_next ()) > 0; )
	{
		UINT nWritten = 0;
		bOK = f_write (&File, pyoko_proj_buf (), (UINT) n, &nWritten) == FR_OK && nWritten == (UINT) n;
		nTotal += (unsigned) n;
	}
	bOK = f_close (&File) == FR_OK && bOK;
	m_Logger.Write (FromKernel, bOK ? LogNotice : LogWarning, "%s %s: %u KB in %u ms", bOK ? "Saved" : "FAILED to save",
			(const char *) Path, nTotal / 1024, (CTimer::GetClockTicks () - nStart) / 1000);
	CString Size;
	Size.Format ("%u KB on the card", nTotal / 1024);
	Msg (Title, bOK ? "Saved" : "Not saved", bOK ? (const char *) Size : "The card failed", m_nProject - 1, 8);
}

void CKernel::ProjectLoad (void)
{
	if (!m_bSD) { m_Logger.Write (FromKernel, LogWarning, "No SD card: cannot load"); Msg ("SD card", "None", "Projects need one"); return; }
	CString Title;
	Title.Format ("Project %d", m_nProject);
	CString Path;
	Path.Format ("SD:/pyoko/project%d.pyk", m_nProject);
	FIL File;
	if (f_open (&File, Path, FA_READ | FA_OPEN_EXISTING) != FR_OK)
	{
		m_Logger.Write (FromKernel, LogWarning, "Nothing saved in project slot %d (%s)", m_nProject, (const char *) Path);
		Msg (Title, "Empty", "Nothing saved there", m_nProject - 1, 8);
		return;
	}
	const unsigned nStart = CTimer::GetClockTicks ();
	pyoko_proj_load_begin ();
	boolean bRead = TRUE, bProject = TRUE;
	for (;;)
	{
		UINT nRead = 0;
		if (f_read (&File, pyoko_proj_buf (), (UINT) pyoko_proj_buf_size (), &nRead) != FR_OK) { bRead = FALSE; break; }
		if (nRead == 0) break;
		if (!pyoko_proj_load_feed ((int) nRead)) { bProject = FALSE; break; }
	}
	f_close (&File);
	if (!bProject || !pyoko_proj_load_end ())
	{
		m_Logger.Write (FromKernel, LogWarning, "%s is not a Pyoko project", (const char *) Path);
		Msg (Title, "Not a project", "The file there is something else", m_nProject - 1, 8);
		return;
	}
	for (int i = 0; i < 2; i++)
	{
		CopyName (m_SmpName[i], pyoko_proj_name (i + 1));
		m_pSmpName[i] = m_SmpName[i][0] ? m_SmpName[i] : "sample";
	}
	AfterLoad ();
	Msg (Title, pyoko_proj_name (0)[0] ? pyoko_proj_name (0) : "Loaded", bRead ? "Loaded" : "Partly loaded: card error", m_nProject - 1, 8);
	m_Logger.Write (FromKernel, bRead ? LogNotice : LogWarning, "%s \"%s\" from %s in %u ms%s", bRead ? "Loaded" : "Partly loaded",
			pyoko_proj_name (0), (const char *) Path, (CTimer::GetClockTicks () - nStart) / 1000,
			bRead ? "" : " (the card could not be read to the end)");
}

void CKernel::Scene (int nScene)
{
	const int n = pyoko_scene_count ();
	m_nScene = (nScene % n + n) % n;
	fl_drum_sel (0);			// the scenes set drum machine A
	pyoko_scene_load (m_nScene);
	m_pSmpName[0] = "demo break"; m_pSmpName[1] = "mallets";
	AfterLoad ();
	m_Logger.Write (FromKernel, LogNotice, "Scene: %s", pyoko_scene_name (m_nScene));
}

// the engine's track numbers: osc440 lanes 0 / 1, samplers 0 / 1 (fl_smp_sel), fl_trk_set's 2, 3, 4, 6
static int VcfTrack (int t) { return t + 1; }

int CKernel::SeqOf (int t)
{
	if (t == 7) return (int) fl_mod_get (3, 11);	// Beads: its seeds

	if (IsOsc (t))
	{
		fl_wave_sel (Lane (t)); int m = (int) fl_wave_cfg_get (0); fl_wave_sel (0);
		return m == 4 ? 1 : m == 3 ? 2 : 0;
	}
	return (int) fl_trk_get (VcfTrack (t), 2);
}

void CKernel::SetSeq (int t, int nSeq)
{
	if (t == 7) { fl_mod_set (3, 11, (float) nSeq); return; }
	if (IsOsc (t))
	{
		fl_wave_sel (Lane (t));
		fl_wave_cfg (0, (float) (nSeq == 1 ? 4 : nSeq == 2 ? 3 : m_nStyle[Lane (t)]));	// the engine's wave modes
		fl_wave_sel (0);
	}
	else fl_trk_set (VcfTrack (t), 2, (float) nSeq);
}

void CKernel::Pattern (int t, int &nSteps, int &nHits, int &nRot)
{
	if (t == 7)
	{
		nSteps = (int) fl_mod_get (3, 14); nHits = (int) fl_mod_get (3, 15); nRot = (int) fl_mod_get (3, 16);
		return;
	}
	if (IsOsc (t))
	{
		fl_wave_sel (Lane (t));
		nSteps = (int) fl_wave_cfg_get (6); nHits = (int) fl_wave_cfg_get (7); nRot = (int) fl_wave_cfg_get (8);
		fl_wave_sel (0);
	}
	else if (t == 1 || t == 3)
	{
		fl_smp_sel (t == 3);
		nSteps = (int) fl_smp_get (11); nHits = (int) fl_smp_get (12); nRot = (int) fl_smp_get (13);
		fl_smp_sel (0);
	}
	else if (IsDrums (t))
	{
		nSteps = (int) fl_drum_get (m_nDrumVoice, 7); nHits = (int) fl_drum_get (m_nDrumVoice, 8);
		nRot = (int) fl_drum_get (m_nDrumVoice, 9);
	}
	else if (t == 6)
	{
		nSteps = (int) fl_trk_get (7, 58); nHits = (int) fl_trk_get (7, 59); nRot = (int) fl_trk_get (7, 60);
	}
	else
	{
		nSteps = (int) fl_trk_get (t + 1, 30); nHits = (int) fl_trk_get (t + 1, 31); nRot = (int) fl_trk_get (t + 1, 32);
	}
}

void CKernel::SetPattern (int t, int nSteps, int nHits, int nRot)
{
	if (t == 7) { fl_mod_set (3, 14, (float) nSteps); fl_mod_set (3, 15, (float) nHits); fl_mod_set (3, 16, (float) nRot); return; }
	if (IsOsc (t)) { fl_wave_sel (Lane (t)); fl_wave_euclid (nSteps, nHits, nRot); fl_wave_sel (0); }
	else if (t == 1 || t == 3)
	{
		fl_smp_sel (t == 3);
		fl_smp_set (11, (float) nSteps); fl_smp_set (12, (float) nHits); fl_smp_set (13, (float) nRot);
		fl_smp_sel (0);
	}
	else if (IsDrums (t))
	{
		fl_drum_set (m_nDrumVoice, 7, (float) nSteps); fl_drum_set (m_nDrumVoice, 8, (float) nHits);
		fl_drum_set (m_nDrumVoice, 9, (float) nRot);
	}
	else if (t == 6) { fl_trk_set (7, 58, (float) nSteps); fl_trk_set (7, 59, (float) nHits); fl_trk_set (7, 60, (float) nRot); }
	else { fl_trk_set (t + 1, 30, (float) nSteps); fl_trk_set (t + 1, 31, (float) nHits); fl_trk_set (t + 1, 32, (float) nRot); }
}

// osc440 keeps its filters in the voice (parameter ids), the others in their track's VCF
static const int kOscVcf[7] = {20, 21, 2, 7, 3, 8, 12};
float CKernel::Vcf (int t, int k)
{
	if (IsOsc (t)) { fl_wave_sel (Lane (t)); float v = fl_wave_get (kOscVcf[k]); fl_wave_sel (0); return v; }
	return fl_trk_get (VcfTrack (t), 10 + k);
}

void CKernel::SetVcf (int t, int k, float v)
{
	if (IsOsc (t)) { fl_wave_sel (Lane (t)); fl_wave_set (kOscVcf[k], v); fl_wave_sel (0); }
	else fl_trk_set (VcfTrack (t), 10 + k, v);
}

bool CKernel::TrackOn (int t)
{
	if (t == 7) return fl_get (20) > 0.5f;
	if (IsOsc (t)) { fl_wave_sel (Lane (t)); bool on = fl_wave_cfg_get (4) < 0.5f; fl_wave_sel (0); return on; }
	return fl_trk_get (VcfTrack (t), 0) > 0.5f;
}

void CKernel::SetTrackOn (int t, bool bOn)
{
	if (t == 7) { fl_mod_set (3, 0, bOn ? 1.f : 0.f); return; }
	if (IsOsc (t)) { fl_wave_sel (Lane (t)); fl_wave_cfg (4, bOn ? 0.f : 1.f); fl_wave_sel (0); }
	else fl_trk_set (VcfTrack (t), 0, bOn ? 1.f : 0.f);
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
			HandleKey ('L');	// the next scene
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
	const int t = m_nTrack, nModels = fl_num_filters ();
	unsigned nMs = CTimer::GetClockTicks () / 1000;
	int nShow = 0;			// the screen the key shows: 0 none, else a TPyokoScreen

	// the modal voice (7) has no VCF: the VCF keys play its resonator - [ ] model, f/F geometry, g/G brightness,
	// e/E damping, r/R position, { } space
	// Beads (8): [ ] its input (the mix, tracks 1-7, external), f/F time, g/G size, e/E density, r/R feedback,
	// { } dry / wet, a/A reverb, j/J pitch, o/O its level, p freeze, k quality, h/H the codec's hiss
	if (t == 7 && c && strchr ("[]{}fFgGeErRaAjJoOpkhH", c))
	{
		auto nudge = [] (int k, float d, float lo, float hi) { fl_mod_set (3, k, Clamp (fl_mod_get (3, k) + d, lo, hi)); };
		const float d = (c >= 'A' && c <= 'Z') || c == '}' ? 0.05f : -0.05f;
		switch (c)
		{
		case '[': case ']': fl_mod_set (3, 12, (float) (((int) fl_mod_get (3, 12) + (c == ']' ? 1 : 8)) % 9)); break;
		case 'f': case 'F': nudge (1, d, 0.f, 1.f); break;
		case 'g': case 'G': nudge (2, d, 0.f, 1.f); break;
		case 'e': case 'E': nudge (5, d, 0.f, 1.f); break;
		case 'r': case 'R': nudge (6, d, 0.f, 1.f); break;
		case '{': case '}': nudge (7, d, 0.f, 1.f); break;
		case 'a': case 'A': nudge (8, d, 0.f, 1.f); break;
		case 'j': case 'J': nudge (4, c == 'J' ? 1.f : -1.f, -24.f, 24.f); break;
		case 'o': case 'O': nudge (13, d, 0.f, 1.5f); break;
		case 'p': fl_mod_set (3, 9, fl_mod_get (3, 9) > 0.5f ? 0.f : 1.f); break;
		case 'k': fl_mod_set (3, 10, (float) (((int) fl_mod_get (3, 10) + 1) % 4)); break;
		case 'h': case 'H':
			fl_mod_set (3, 17, Clamp (fl_mod_get (3, 17) + (c == 'H' ? 0.25f : -0.25f), 0.f, 4.f));
			m_Logger.Write (FromKernel, LogNotice, "Beads' codec hiss: %d%%", (int) (fl_mod_get (3, 17) * 100.f + 0.5f));
			break;
		}
		pyoko_ui::Show (ScreenTrack, nMs);
		UiSettings ();
		PrintStatus ();
		return;
	}
	if (t == 6 && c && strchr ("[]{}fFgGeErR", c))
	{
		auto nudge = [] (int k, float d) { fl_trk_set (7, k, Clamp (fl_trk_get (7, k) + d, 0.f, 1.f)); };
		const float d = (c >= 'A' && c <= 'Z') || c == '}' ? 0.05f : -0.05f;
		if (c == '[' || c == ']') fl_trk_set (7, 40, (float) (((int) fl_trk_get (7, 40) + (c == ']' ? 1 : 2)) % 3));
		else if (c == '{' || c == '}') nudge (54, d);
		else nudge (c == 'f' || c == 'F' ? 50 : c == 'g' || c == 'G' ? 51 : c == 'e' || c == 'E' ? 52 : 53, d);
		pyoko_ui::Show (ScreenTrack, nMs);
		UiSettings ();
		PrintStatus ();
		return;
	}

	switch (c)
	{
	case ' ': m_bPlaying = !m_bPlaying; m_Logger.Write (FromKernel, LogNotice, m_bPlaying ? "Play" : "Pause"); return;
	case 'L': case 'l': Scene (m_nScene + (c == 'L' ? 1 : -1)); nShow = ScreenTrack; break;
	case 't': case 'T': fl_set (4, Clamp (fl_get (4) + (c == 'T' ? 2.f : -2.f), 40.f, 240.f)); break;
	case 's': case 'S':
	{
		int sw = ClampI ((int) (fl_get (7) * 50.f + 50.5f) + (c == 'S' ? 2 : -2), 50, 70);
		fl_set (7, (float) (sw - 50) / 50.f);
		break;
	}
	case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8': SelectSlot (c - '0'); nShow = ScreenTrack; break;
	case 'M':			// the track's machine: the next one with a free instance
	{
		const int cur = (int) fl_slot_get (m_nSlot, 0);
		for (int k = 1; k <= 6; k++)
		{
			const int want = (cur + k - 1) % 6 + 1;
			fl_slot_set (m_nSlot, 0, (float) want);
			if ((int) fl_slot_get (m_nSlot, 0) == want) break;
		}
		SelectSlot (m_nSlot);
		if (!TrackOn (m_nTrack)) SetTrackOn (m_nTrack, true);
		m_Logger.Write (FromKernel, LogNotice, "Track %d: %s", m_nSlot, kTrackName[m_nTrack]);
		nShow = ScreenTrack;
		break;
	}
	case '/': case '<': case '>': case 'I': case 'K': FxKey (c); nShow = ScreenTFx; break;
	case '|':			// the track's output: the master > bus 1 > bus 2
		fl_slot_set (m_nSlot, 6, (float) (((int) fl_slot_get (m_nSlot, 6) + 1) % 3));
		nShow = ScreenTFx;
		break;
	case '`':			// the FX keys on: the track > bus 1 > bus 2
		m_nFxTarget = (m_nFxTarget + 1) % 3;
		nShow = ScreenTFx;
		break;
	case 'Z':			// performance: the track being edited muted / back (its machine plays on, in time)
		fl_slot_set (m_nSlot, 8, fl_slot_get (m_nSlot, 8) > 0.5f ? 0.f : 1.f);
		{
			CString Mutes;
			for (int s = 1; s <= 8; s++) { CString c; c.Format ("%c", fl_slot_get (s, 8) > 0.5f ? '.' : '0' + s); Mutes.Append (c); }
			m_Logger.Write (FromKernel, LogNotice, "Track %d %s  (playing: %s)", m_nSlot, fl_slot_get (m_nSlot, 8) > 0.5f ? "muted" : "back", (const char *) Mutes);
		}
		pyoko_ui::Show (ScreenPerf, nMs);
		UiSettings ();
		return;
	case '9': case '0':		// performance: the fader towards scene A / B (an eighth a press)
		fl_perf_set (-1, 0, 0, fl_perf_get (-1, 0, 0) + (c == '0' ? 0.125f : -0.125f));
		{
			const int n = (int) (fl_perf_get (-1, 0, 0) * 8.f + .5f);
			char Bar[10]; for (int i = 0; i < 8; i++) Bar[i] = i < n ? '#' : '-'; Bar[8] = 0;
			m_Logger.Write (FromKernel, LogNotice, "Fader A [%s] B  %d%%", Bar, n * 100 / 8);
		}
		pyoko_ui::Show (ScreenPerf, nMs);
		UiSettings ();
		return;
	case '*':			// performance: fill on / off (the steps' FILL conditions)
		fl_seq_set (0, 9, fl_seq_get (0, 9) > 0.5f ? 0.f : 1.f);
		m_Logger.Write (FromKernel, LogNotice, "Fill %s", fl_seq_get (0, 9) > 0.5f ? "on" : "off");
		pyoko_ui::Show (ScreenPerf, nMs);
		UiSettings ();
		return;
	case 'W':			// MIDI: follow its clock (Start / Stop / Continue too) or not
		fl_midi_set (1, fl_midi_get (1) > 0.5f ? 0.f : 1.f);
		m_Logger.Write (FromKernel, LogNotice, "MIDI clock: %s", fl_midi_get (1) > 0.5f ? "followed (the tempo comes from it)" : "ignored (own tempo)");
		Msg ("MIDI clock", fl_midi_get (1) > 0.5f ? "Followed" : "Own tempo", fl_midi_get (1) > 0.5f ? "Start stop and tempo from it" : "Its clock is ignored");
		return;
	case 'Q':			// MIDI channels: any plays the track being edited, or channel n plays track n
		fl_midi_set (2, fl_midi_get (2) > 0.5f ? 0.f : 1.f);
		m_Logger.Write (FromKernel, LogNotice, "MIDI notes: %s", fl_midi_get (2) > 0.5f ? "channel n plays track n" : "any channel plays the track being edited");
		Msg ("MIDI notes", fl_midi_get (2) > 0.5f ? "Channel = track" : "Edited track", fl_midi_get (2) > 0.5f ? "Channel n plays track n" : "Any channel plays it");
		return;
	case '$':			// projects: the next slot (1..8), ! save to it, @ load it
		m_nProject = m_nProject % 8 + 1;
		if (m_bSD)
		{
			CString Path; Path.Format ("SD:/pyoko/project%d.pyk", m_nProject);
			FILINFO Info;
			const boolean bThere = f_stat (Path, &Info) == FR_OK;
			m_Logger.Write (FromKernel, LogNotice, "Project slot %d: %s", m_nProject, bThere ? "saved" : "empty");
			CString Line; Line.Format ("Slot %d", m_nProject);
			Msg ("Project", Line, bThere ? "Saved there" : "Empty", m_nProject - 1, 8);
		}
		else { m_Logger.Write (FromKernel, LogNotice, "Project slot %d (no SD card)", m_nProject); Msg ("SD card", "None", "Projects need one"); }
		return;
	case '!':
		ProjectSave ();
		return;
	case '@':
		ProjectLoad ();
		pyoko_ui::Show (ScreenTrack, nMs);
		UiSettings ();
		return;
	case '%': case '^':		// samples on the SD card (SD:/samples): the next / previous WAV, & loads it
		SampleBrowse (c == '%' ? 1 : -1);
		return;
	case '&':
		SampleLoad ();
		pyoko_ui::Show (ScreenTrack, nMs);
		UiSettings ();
		return;
	case '~':			// the master compressor on / off
		fl_master_set (0, fl_master_get (0) > 0.5f ? 0.f : 1.f);
		m_Logger.Write (FromKernel, LogNotice, "Master compressor %s", fl_master_get (0) > 0.5f ? "on" : "off");
		nShow = ScreenTFx;
		break;
	// the track's step sequencer: # on / off (turned on empty, it takes the lane), ; : the step, ' its trig,
	// _ + its transposition (the drums: the next voice set; the sampler: its slice), " its condition
	case 'X': case 'Y':		// LFO 1: the next control it moves (X) / the next shape (Y)
	{
		// per machine (kernel.h IsOsc...): osc440 filters, the VCF tracks' filter, the modal voice's resonator; then
		// the track's level, pan and sends
		static const int kOsc[] = {-1, 1002, 1007, 1003, 1105, 2, 3, 4, 5};
		static const int kVcf[] = {-1, 2012, 2014, 2018, 2, 3, 4, 5};
		static const int kModal[] = {-1, 2050, 2051, 2052, 2053, 2054, 2, 3, 4, 5};
		static const int kBeads[] = {-1, 5001, 5002, 5005, 5007, 2, 3, 4, 5};
		const int *L = IsOsc (t) ? kOsc : t == 6 ? kModal : t == 7 ? kBeads : kVcf;
		const int n = IsOsc (t) ? 9 : t == 6 ? 10 : t == 7 ? 9 : 8;
		if (c == 'Y') fl_lfo_set (m_nSlot, 0, 1, (float) (((int) fl_lfo_get (m_nSlot, 0, 1) + 1) % 7));
		else
		{
			const int cur = (int) fl_lfo_get (m_nSlot, 0, 0);
			int i = 0;
			while (i < n && L[i] != cur) i++;
			fl_lfo_set (m_nSlot, 0, 0, (float) L[(i + 1) % n]);
			if (fl_lfo_get (m_nSlot, 0, 4) == 0.f) fl_lfo_set (m_nSlot, 0, 4, 0.3f);	// a depth to hear it with
		}
		nShow = ScreenLfo;
		break;
	}
	case 'P':			// the next pattern (A-D), from the next bar
		fl_pat_set (0, (float) (((int) fl_pat_get (0) + 1) % 4));
		m_Logger.Write (FromKernel, LogNotice, "Pattern %c from the next bar", "ABCD"[(int) fl_pat_get (1) & 3]);
		nShow = ScreenSteps;
		break;
	case '#': case ';': case ':': case '\'': case '_': case '+': case '"':
	{
		const int s = m_nSlot, len = (int) fl_seq_get (s, 1);
		if (c == '#') fl_seq_set (s, 0, fl_seq_get (s, 0) > 0.5f ? 0.f : 1.f);
		else if (c == ';' || c == ':') m_nStep = (m_nStep + (c == ':' ? 1 : len - 1)) % (len > 0 ? len : 16);
		else if (c == '\'') fl_step_set (s, m_nStep, 0, fl_step_get (s, m_nStep, 0) > 0.5f ? 0.f : 1.f);
		else if (c == '"') fl_step_set (s, m_nStep, 5, (float) (((int) fl_step_get (s, m_nStep, 5) + 1) % 20));
		else
		{
			const float n = fl_step_get (s, m_nStep, 1), d = c == '+' ? 1.f : -1.f;
			fl_step_set (s, m_nStep, 1, IsDrums (t) ? (float) (((int) n + (int) d + 15) % 15 + 1) : n + d);
		}
		nShow = ScreenSteps;
		break;
	}
	case 'c':			// the song's progression
		fl_wave_cfg (5, (float) (((int) fl_wave_cfg_get (5) + 1) % fl_num_progressions ()));
		nShow = ScreenTrack;
		break;

	// the edited track: on / off, sequencer, Euclidean pattern, VCF
	case 'm': SetTrackOn (t, !TrackOn (t)); nShow = ScreenTrack; break;
	case 'q': SetSeq (t, (SeqOf (t) + 1) % (t == 7 ? 4 : 3)); nShow = ScreenTrack; break;
	case 'z': case 'x': case ',': case '.': case 'v': case 'b':
	{
		int n, k, r;
		Pattern (t, n, k, r);
		if (c == 'z') k--;
		if (c == 'x') k++;
		if (c == ',') n--;
		if (c == '.') n++;
		if (c == 'v') r--;
		if (c == 'b') r++;
		n = ClampI (n, 1, 16); k = ClampI (k, 0, n); r = (r % n + n) % n;
		SetPattern (t, n, k, r);
		nShow = ScreenTrack;
		break;
	}
	case '[': case ']': SetVcf (t, 0, (float) (((int) Vcf (t, 0) + (c == ']' ? 1 : nModels - 1)) % nModels)); nShow = ScreenFilter; break;
	case '{': case '}': SetVcf (t, 1, (float) (((int) Vcf (t, 1) + (c == '}' ? 1 : nModels - 1)) % nModels)); nShow = ScreenFilter; break;
	case 'f': case 'F': SetVcf (t, 2, Clamp (Vcf (t, 2) + (c == 'F' ? 3.f : -3.f), 20.f, 135.f)); nShow = ScreenFilter; break;
	case 'g': case 'G': SetVcf (t, 3, Clamp (Vcf (t, 3) + (c == 'G' ? 3.f : -3.f), 20.f, 135.f)); nShow = ScreenFilter; break;
	case 'e': case 'E': SetVcf (t, 4, Clamp (Vcf (t, 4) + (c == 'E' ? 0.05f : -0.05f), 0.f, 1.f)); nShow = ScreenFilter; break;
	case 'r': case 'R': SetVcf (t, 5, Clamp (Vcf (t, 5) + (c == 'R' ? 0.05f : -0.05f), 0.f, 1.f)); nShow = ScreenFilter; break;
	case 'p': if (t == 6) return; SetVcf (t, 6, Vcf (t, 6) > 0.5f ? 0.f : 1.f); nShow = ScreenFilter; break;

	// osc440 (tracks 1, 5): preset, style, octave; the bass (6): pattern, octave
	case 'n': case 'N':
		if (!IsOsc (t)) return;
		{
			const int nc = pyoko_preset_count (), cur = pyoko_lane_preset (Lane (t));
			float keep[7];
			for (int k = 0; k < 7; k++) keep[k] = Vcf (t, k);
			pyoko_load_preset_lane (Lane (t), ((cur < 0 ? 0 : cur) + (c == 'n' ? 1 : nc - 1)) % nc);
			for (int k = 0; k < 7; k++) SetVcf (t, k, keep[k]);	// the preset resets the voice; keep its VCF
		}
		nShow = ScreenTrack;
		break;
	case 'y':
		if (IsOsc (t))
		{
			m_nStyle[Lane (t)] = (m_nStyle[Lane (t)] + 1) % 3;
			if (SeqOf (t) == 0) SetSeq (t, 0);
		}
		else if (IsBass (t)) fl_trk_set (t + 1, 29, (float) (((int) fl_trk_get (t + 1, 29) + 1) % 4));
		else if (t == 6) fl_trk_set (7, 57, (float) (((int) fl_trk_get (7, 57) + 1) % 4));
		else if ((t == 1 || t == 3) && SmpKeys (t)) { fl_smp_sel (t == 3); fl_smp_set (35, (float) (((int) fl_smp_get (35) + 1) % 4)); fl_smp_sel (0); }
		else if (IsDrums (t)) fl_drum_set (m_nDrumVoice, 0, fl_drum_get (m_nDrumVoice, 0) > 0.5f ? 0.f : 1.f);
		else return;
		nShow = ScreenTrack;
		break;
	case 'o': case 'O':
		if (IsOsc (t))
		{
			fl_wave_sel (Lane (t));
			fl_wave_cfg (1, (float) ClampI ((int) fl_wave_cfg_get (1) + (c == 'O' ? 1 : -1), -2, 2));
			fl_wave_sel (0);
		}
		else if (IsBass (t)) fl_trk_set (t + 1, 28, (float) ClampI ((int) fl_trk_get (t + 1, 28) + (c == 'O' ? 1 : -1), -2, 2));
		else if (t == 6) fl_trk_set (7, 56, (float) ClampI ((int) fl_trk_get (7, 56) + (c == 'O' ? 1 : -1), -2, 2));
		else if ((t == 1 || t == 3) && SmpKeys (t))
		{
			fl_smp_sel (t == 3); fl_smp_set (34, (float) ClampI ((int) fl_smp_get (34) + (c == 'O' ? 1 : -1), -2, 2)); fl_smp_sel (0);
		}
		else return;
		nShow = ScreenTrack;
		break;

	// the samplers (2, 4): demo, resample, pitch; the drums (3): voice, its note
	case 'k':
		if (t == 6)			// the modal voice: the next exciter
		{
			m_nExciter = (m_nExciter + 1) % 4;
			const float *x = kExciter[m_nExciter];
			fl_trk_set (7, 42, x[0]); fl_trk_set (7, 44, x[1]); fl_trk_set (7, 47, x[2]); fl_trk_set (7, 41, x[3]);
			nShow = ScreenTrack;
			break;
		}
		if (t != 1 && t != 3) return;
		{
			// the track's demo, then the e-piano multisample (KEYS), and back
			const bool multi = m_pSmpName[t == 3][0] != 'e';
			fl_smp_sel (t == 3);
			if (multi) { fl_smp_demo_kind (2); fl_smp_set (2, 0.f); fl_smp_set (14, 0.f); }
			else { fl_smp_demo (); fl_smp_set (6, 1.f); fl_smp_set (16, t == 1 ? 1.f : 0.f); }
			fl_smp_sel (0);
			m_pSmpName[t == 3] = multi ? "e-piano multi" : t == 3 ? "mallets" : "demo break";
		}
		nShow = ScreenTrack;
		break;
	case 'w':
		if (t != 1 && t != 3) return;
		fl_smp_sel (t == 3); fl_smp_arm (2); fl_smp_sel (0);
		m_pSmpName[t == 3] = "resampled";
		pyoko_ui::Show (ScreenTrack, nMs);
		UiSettings ();
		m_Logger.Write (FromKernel, LogNotice, "Resample armed: 2 bars from the next downbeat");
		return;
	case 'j': case 'J':
		if (t == 1 || t == 3)
		{
			fl_smp_sel (t == 3);
			fl_smp_set (2, Clamp (fl_smp_get (2) + (c == 'J' ? 1.f : -1.f), -24.f, 24.f));
			fl_smp_sel (0);
		}
		else if (IsDrums (t)) fl_drum_set (m_nDrumVoice, 1, Clamp (fl_drum_get (m_nDrumVoice, 1) + (c == 'J' ? 1.f : -1.f), 20.f, 90.f));
		else if (t == 6)		// the modal voice: the exciters' timbres together
			for (int k = 43; k <= 49; k += 3) fl_trk_set (7, k, Clamp (fl_trk_get (7, k) + (c == 'J' ? 0.05f : -0.05f), 0.f, 1.f));
		else return;
		nShow = ScreenTrack;
		break;
	case 'a': if (t == 6) { fl_trk_set (7, 41, Clamp (fl_trk_get (7, 41) - 0.05f, 0.f, 1.f)); nShow = ScreenTrack; break; }
		if (!IsDrums (t)) return; m_nDrumVoice = (m_nDrumVoice + 1) % 4; nShow = ScreenTrack; break;
	case 'A': if (t == 6) { fl_trk_set (7, 41, Clamp (fl_trk_get (7, 41) + 0.05f, 0.f, 1.f)); nShow = ScreenTrack; break; }
		if (!IsDrums (t)) return; fl_drum_set (m_nDrumVoice, 6, fl_drum_get (m_nDrumVoice, 6) > 0.5f ? 0.f : 1.f); nShow = ScreenTrack; break;

	// FX
	case 'B': fl_mod_set (3, 0, fl_get (20) > 0.5f ? 0.f : 1.f); nShow = ScreenFx; break;
	case 'V': fl_vin_set (0, fl_get (30) > 0.5f ? 0.f : 1.f); nShow = ScreenVinyl; break;
	case 'C': fl_vin_set (6, fl_get (36) > 0.5f ? 0.f : 1.f); nShow = ScreenVinyl; break;
	case 'h': case 'H': fl_vin_set (1, (float) ClampI ((int) fl_get (31) + (c == 'H' ? 8 : -8), 0, 127)); nShow = ScreenVinyl; break;
	case 'u': case 'U': fl_vin_set (2, (float) ClampI ((int) fl_get (32) + (c == 'U' ? 8 : -8), 0, 127)); nShow = ScreenVinyl; break;
	case 'd': case 'D': fl_vin_set (3, (float) ClampI ((int) fl_get (33) + (c == 'D' ? 8 : -8), 0, 127)); nShow = ScreenVinyl; break;
	case '(': case ')': fl_vin_set (4, Clamp (fl_get (34) + (c == ')' ? 1.f : -1.f), -12.f, 18.f)); nShow = ScreenVinyl; break;
	case '-': case '=': fl_vin_set (5, Clamp (fl_get (35) + (c == '=' ? 1.f : -1.f), -24.f, 12.f)); nShow = ScreenVinyl; break;

	case '\t': pyoko_ui::Next (1, nMs); UiSettings (); return;
	case '?': PrintHelp (); return;
	case 'i': break;
	default: return;
	}
	if (nShow) pyoko_ui::Show (nShow, nMs);
	UiSettings ();
	PrintStatus ();
}

void CKernel::UiState (TUiState &S)
{
	S.bPlaying = m_bPlaying; S.nTrack = m_nTrack; S.nSlot = m_nSlot; S.nFxFocus = m_nFxFocus; S.nDrumVoice = m_nDrumVoice;
	S.nStep = m_nStep; S.nFxTarget = m_nFxTarget;
	S.pScene = pyoko_scene_name (m_nScene);
	S.pSmpName[0] = m_pSmpName[0]; S.pSmpName[1] = m_pSmpName[1];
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
	const int prog = (int) fl_wave_cfg_get (5);
	m_Logger.Write (FromKernel, LogNotice, "%s | %s, %.0f BPM, swing %d%%, %s %s %s %s | editing track %d",
			m_bPlaying ? "playing" : "paused", pyoko_scene_name (m_nScene), (double) fl_get (4),
			(int) (fl_get (7) * 50.f + 50.5f), fl_chord_name (prog, 0), fl_chord_name (prog, 1),
			fl_chord_name (prog, 2), fl_chord_name (prog, 3), m_nSlot);
	for (int s = 1; s <= 8; s++)
	{
		const int t = (int) fl_slot_get (s, 1) - 1;
		if (t < 0) { m_Logger.Write (FromKernel, LogNotice, "%c %d (no machine)", s == m_nSlot ? '>' : ' ', s); continue; }
		char Fx[96];
		{
			const int i1 = (int) fl_slot_get (s, 10) % 6, i2 = (int) fl_slot_get (s, 20) % 6;
			CString F;
			F.Format ("FX %s > %s, level %d%%, pan %d, sends %d%% / %d%%", kInsName[i1], kInsName[i2],
				  (int) (fl_slot_get (s, 2) * 100.f + .5f), (int) (fl_slot_get (s, 3) * 100.f), (int) (fl_slot_get (s, 4) * 100.f + .5f),
				  (int) (fl_slot_get (s, 5) * 100.f + .5f));
			strncpy (Fx, (const char *) F, sizeof Fx - 1); Fx[sizeof Fx - 1] = 0;
		}
		m_Logger.Write (FromKernel, LogNotice, "    %s", Fx);
		if (t == 7)
		{
			int n, k, r;
			Pattern (t, n, k, r);
			static const char *const kQuality[4] = {"dirty tape", "clean tape", "vintage", "digital"};
			m_Logger.Write (FromKernel, LogNotice, "%c %d %-9s %-3s on %s, seeds: %s, E(%d,%d)+%d, %s%s, wet %d%%, level %d%%",
					s == m_nSlot ? '>' : ' ', s, kTrackName[7], TrackOn (7) ? "on" : "off",
					kBeadsSrc[(int) fl_mod_get (3, 12) % 9], kBeadsSeed[SeqOf (7) & 3], k, n, r,
					kQuality[(int) fl_mod_get (3, 10) & 3], fl_mod_get (3, 9) > 0.5f ? ", frozen" : "",
					(int) (fl_mod_get (3, 7) * 100.f + .5f), (int) (fl_mod_get (3, 13) * 100.f + .5f));
			continue;
		}
		if (t == 6)
		{
			int n, k, r;
			Pattern (t, n, k, r);
			m_Logger.Write (FromKernel, LogNotice, "%c %d %-9s %-3s %s, %s, oct %d, bow %d%% blow %d%% strike %d%% | %s | E(%d,%d)+%d",
					s == m_nSlot ? '>' : ' ', s, kTrackName[6], TrackOn (6) ? "on" : "off",
					kModalModel[(int) fl_trk_get (7, 40) % 3], kModalPattern[(int) fl_trk_get (7, 57) & 3],
					(int) fl_trk_get (7, 56), (int) (fl_trk_get (7, 42) * 100.f + .5f), (int) (fl_trk_get (7, 44) * 100.f + .5f),
					(int) (fl_trk_get (7, 47) * 100.f + .5f), kSeqName[SeqOf (6) % 3], k, n, r);
			continue;
		}
		int n, k, r;
		Pattern (t, n, k, r);
		CString Src;
		if (IsOsc (t))
		{
			const int pre = pyoko_lane_preset (Lane (t));
			fl_wave_sel (Lane (t)); int oct = (int) fl_wave_cfg_get (1); fl_wave_sel (0);
			Src.Format ("%s / %s, %s, oct %d", pre >= 0 ? pyoko_preset_group (pre) : "-", pre >= 0 ? pyoko_preset_name (pre) : "-",
				    kStyleName[m_nStyle[Lane (t)]], oct);
		}
		else if (t == 1 || t == 3)
		{
			fl_smp_sel (t == 3); float pitch = fl_smp_get (2), pat = fl_smp_get (35), oct = fl_smp_get (34); fl_smp_sel (0);
			if (SmpKeys (t)) Src.Format ("%s, KEYS: %s, oct %d, pitch %d st", m_pSmpName[t == 3], kKeysPattern[(int) pat & 3], (int) oct, (int) pitch);
			else Src.Format ("%s, pitch %d st", m_pSmpName[t == 3], (int) pitch);
		}
		else if (IsDrums (t)) Src.Format ("editing the %s (E(%d,%d)+%d)", kVoiceName[m_nDrumVoice], k, n, r);
		else Src.Format ("%s, oct %d", kPatternName[(int) fl_trk_get (t + 1, 29) & 3], (int) fl_trk_get (t + 1, 28));
		m_Logger.Write (FromKernel, LogNotice, "%c %d %-9s %-3s %s | %s%s | VCF %s %.0f / %s %.0f", s == m_nSlot ? '>' : ' ',
				s, kTrackName[t], TrackOn (t) ? "on" : "off", (const char *) Src, kSeqName[SeqOf (t)],
				t == 2 ? "" : "", fl_filter_name ((int) Vcf (t, 0)), (double) Vcf (t, 2),
				fl_filter_name ((int) Vcf (t, 1)), (double) Vcf (t, 3));
	}
	{
		CString Ch;
		for (int i = 0; i < (int) fl_pat_get (3); i++) { CString c; c.Format ("%c", "ABCD"[(int) fl_pat_get (10 + i) & 3]); Ch.Append (c); }
		m_Logger.Write (FromKernel, LogNotice, "  Pattern %c%s, chain %s %s", "ABCD"[(int) fl_pat_get (0) & 3],
				fl_pat_get (1) >= 0.f ? " (next bar: another)" : "", (const char *) Ch, fl_pat_get (2) > 0.5f ? "on" : "off");
	}
	m_Logger.Write (FromKernel, LogNotice, "  Sends: reverb size %d%% tone %d%% return %d%% | delay %.2g 16ths, feedback %d%%, return %d%%%s",
			(int) (fl_send_get (0, 0) * 100.f + .5f), (int) (fl_send_get (0, 1) * 100.f + .5f), (int) (fl_send_get (0, 2) * 100.f + .5f),
			(double) fl_send_get (1, 0), (int) (fl_send_get (1, 1) * 100.f + .5f), (int) (fl_send_get (1, 3) * 100.f + .5f),
			fl_send_get (1, 4) > 0.5f ? ", ping-pong" : "");
	m_Logger.Write (FromKernel, LogNotice, "  FX: Beads %s | Vinyl Sim %s, comp %d (%s), noise %d, wow %d, in %.0f dB, out %.0f dB",
			fl_get (20) > 0.5f ? "on" : "off", fl_get (30) > 0.5f ? "on" : "off", (int) fl_get (31),
			fl_get (36) > 0.5f ? "reconstructed" : "firmware", (int) fl_get (32), (int) fl_get (33),
			(double) fl_get (34), (double) fl_get (35));
}

void CKernel::PrintHelp (void)
{
	m_Logger.Write (FromKernel, LogNotice,
		"Keys: space play/pause, l/L scene -/+, t/T tempo, s/S swing, c chords, 1-8 edit track, M its machine, Tab screen, i status, ? help");
	m_Logger.Write (FromKernel, LogNotice,
		"Perform: Z mute the track, 9 / 0 fader to scene A / B, * fill | MIDI (USB): W follow its clock, Q channels (edited track / channel n = track n) | Projects (SD:/pyoko): $ next slot 1-8, ! save to it, @ load it | Samples (SD:/samples, WAV): %% / ^ next / previous, & load into the track's sampler");
	m_Logger.Write (FromKernel, LogNotice,
		"Track: m on/off, q sequencer (Euclid/Marbles/shift), z/x hits, ,/. steps, v/b rotate, [ ] { } filter models, "
		"f/F g/G cutoffs, e/E r/R resonances, p series/parallel");
	m_Logger.Write (FromKernel, LogNotice,
		"Osc (1, 5): n/N preset, y chords/arp/bass, o/O octave | Samplers (2, 4): k demo, w resample, j/J pitch | "
		"Drums (3): a voice, A voice on/off, y model, j/J tune | Bass (6): y pattern, o/O octave");
	m_Logger.Write (FromKernel, LogNotice,
		"Modal (7): k exciter (strike/bow/blow/bow+strike), a/A contour, j/J timbre, y pattern, o/O octave, "
		"[ ] resonator model, f/F geometry, g/G brightness, e/E damping, r/R position, { } space");
	m_Logger.Write (FromKernel, LogNotice,
		"Beads (8): [ ] input (mix, tracks 1-7, external), q seeds (density/notes/16ths/lane), f/F time, g/G size, "
		"e/E density, r/R feedback, { } dry/wet, a/A reverb, j/J pitch, o/O level, p freeze, k quality");
	m_Logger.Write (FromKernel, LogNotice,
		"Track FX: I / K insert 1 / 2 type, / the next control (inserts, level, pan, sends, the reverb, delay, chorus, "
		"LFO 1, the master compressor), < > change it, | the track's output (master / bus 1 / bus 2), ` the FX keys on the "
		"track / bus 1 / bus 2, ~ the master compressor on / off");
	m_Logger.Write (FromKernel, LogNotice,
		"Steps: # on/off (from the lane), ; : step -/+, ' trig, _ + transpose (drums: voices; sampler: slice), \" condition, "
		"P the next pattern (A-D, from the next bar) | LFO 1: X the control it moves, Y its shape, / < > its rate and depth");
	m_Logger.Write (FromKernel, LogNotice,
		"FX: B Beads on/off | V Vinyl Sim on/off, h/H comp, u/U noise, d/D wow, ( ) input dB, - = output dB, "
		"C compressor firmware/reconstructed");
}

void CKernel::SelectSlot (int nSlot)
{
	m_nSlot = nSlot < 1 ? 1 : nSlot > 8 ? 8 : nSlot;
	const int inst = (int) fl_slot_get (m_nSlot, 1);
	m_nTrack = inst > 0 ? inst - 1 : 0;
	fl_drum_sel (m_nTrack == 8 ? 1 : 0);	// the fl_drum_* keys and screens: this track's drum machine
	fl_midi_set (4, (float) m_nSlot);	// MIDI notes play the track being edited
}

// the track FX: '/' steps through the controls, '<' '>' change the one in focus; I / K the inserts' types
void CKernel::FxKey (char c)
{
	// focus: 0-2 insert 1, 3-5 insert 2, 6 level, 7 pan, 8 / 9 sends A / B, 10-12 the reverb, 13-16 the delay, 17 / 18
	// LFO 1's rate (synced) and depth, 19 send C, 20 the chorus's return, 21 the master compressor's amount.
	// The inserts, level, pan and sends are the track's, or the bus's when ` chose one (m_nFxTarget).
	enum { kFocus = 22 };
	const int s = m_nSlot, b = m_nFxTarget;
	auto get = [s, b] (int key) { return b ? fl_bus_get (b, key) : fl_slot_get (s, key); };
	auto set = [s, b] (int key, float v) { if (b) fl_bus_set (b, key, v); else fl_slot_set (s, key, v); };
	if (c == 'I' || c == 'K')
	{
		const int key = c == 'I' ? 10 : 20;
		set (key, (float) (((int) get (key) + 1) % 6));
		return;
	}
	if (c == '/') { m_nFxFocus = (m_nFxFocus + 1) % kFocus; return; }
	const float d = c == '>' ? 1.f : -1.f;
	const int f = m_nFxFocus;
	if (f < 6) { const int key = (f < 3 ? 11 : 21) + f % 3; set (key, Clamp (get (key) + 0.05f * d, 0.f, 1.f)); }
	else if (f == 6) set (2, Clamp (get (2) + 0.05f * d, 0.f, 1.5f));
	else if (f == 7) set (3, Clamp (get (3) + 0.1f * d, -1.f, 1.f));
	else if (f < 10) set (f - 4, Clamp (get (f - 4) + 0.05f * d, 0.f, 1.f));
	else if (f < 13) fl_send_set (0, f - 10, Clamp (fl_send_get (0, f - 10) + 0.05f * d, 0.f, 1.f));
	else if (f == 13)
	{
		static const float kT[9] = {1.f, 1.5f, 2.f, 3.f, 4.f, 6.f, 8.f, 12.f, 16.f};
		int i = 0;
		while (i < 8 && kT[i] < fl_send_get (1, 0) - 0.01f) i++;
		i = ClampI (i + (int) d, 0, 8);
		fl_send_set (1, 0, kT[i]);
	}
	else if (f < 17) fl_send_set (1, f - 13, Clamp (fl_send_get (1, f - 13) + 0.05f * d, 0.f, f == 14 ? 0.95f : 1.f));
	else if (f == 17) fl_lfo_set (s, 0, 2, Clamp (fl_lfo_get (s, 0, 2) + d, 0.f, 9.f));
	else if (f == 18) fl_lfo_set (s, 0, 4, Clamp (fl_lfo_get (s, 0, 4) + 0.05f * d, -1.f, 1.f));
	else if (f == 19) set (7, Clamp (get (7) + 0.05f * d, 0.f, 1.f));
	else if (f == 20) fl_send_set (2, 2, Clamp (fl_send_get (2, 2) + 0.05f * d, 0.f, 1.f));
	else fl_master_set (1, Clamp (fl_master_get (1) + 0.05f * d, 0.f, 1.f));
}

