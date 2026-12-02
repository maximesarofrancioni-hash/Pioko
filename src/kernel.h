// kernel.h - Pyoko on the Pi 4: the engine (core/) over I2S, played from the serial port and two buttons
#pragma once

#include <circle/actled.h>
#include <circle/koptions.h>
#include <circle/devicenameservice.h>
#include <circle/serial.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/timer.h>
#include <circle/cputhrottle.h>
#include <circle/logger.h>
#include <circle/gpiopin.h>
#include <circle/sound/i2ssoundbasedevice.h>
#include <circle/spimaster.h>
#include <circle/types.h>
#include <circle/multicore.h>
#include <circle/memory.h>
#include <SDCard/emmc.h>
#include <circle/usb/usbhcidevice.h>
#include <circle/usb/usbmidi.h>
#include <fatfs/ff.h>
#include "config.h"
#include "screens.h"

enum TShutdownMode
{
	ShutdownNone,
	ShutdownHalt,
	ShutdownReboot
};

// cores 1 and 2 render osc440 A and B each block, core 3 the master (one block behind), core 0 the rest
class CPyokoCores : public CMultiCoreSupport
{
public:
	CPyokoCores (void) : CMultiCoreSupport (CMemorySystem::Get ()) {}
	void Run (unsigned nCore) override;
};

class CKernel
{
public:
	CKernel (void);
	~CKernel (void);

	boolean Initialize (void);
	TShutdownMode Run (void);

private:
	void FillQueue (unsigned nFrames);
	void Render (void);			// one block: on the cores when they run, else on this one
	void HandleKey (char c);
	void PollButtons (void);
	void PrintHelp (void);
	void PrintStatus (void);

	// the keys work on the engine's values (its getters), on the track they edit
	void Scene (int nScene);
	bool IsOsc (int t) const { return t == 0 || t == 4; }
	bool IsDrums (int t) const { return t == 2 || t == 8; }		// drum machines A, B
	bool IsBass (int t) const { return t == 5 || t == 9; }		// basses A, B
	void SelectSlot (int nSlot);		// the track (slot) the keys edit, and its instance
	void FxKey (char c);			// the track FX: / focus, < > adjust, I / K insert types
	int Lane (int t) const { return t == 4 ? 1 : 0; }
	int SeqOf (int t);
	void SetSeq (int t, int nSeq);
	void Pattern (int t, int &nSteps, int &nHits, int &nRot);
	void SetPattern (int t, int nSteps, int nHits, int nRot);
	float Vcf (int t, int k);		// k: 0 / 1 models, 2 / 3 cutoffs, 4 / 5 resonances, 6 parallel
	void SetVcf (int t, int k, float v);
	bool TrackOn (int t);
	void SetTrackOn (int t, bool bOn);
	void UiState (TUiState &S);
	void UiSettings (void);		// after a key: the display shows it
	void PollDisplay (void);
	void ProjectSave (void);		// the engine's state as SD:/pyoko/project<n>.pyk (core/project.h)
	void ProjectLoad (void);
	void AfterLoad (void);			// a scene's or a project's: the keys' state follows the engine's
	int ScanSamples (void);			// the WAVs in SD:/samples, sorted: how many
	void SampleBrowse (int nDir);		// the next / previous one (shown, not loaded)
	void SampleLoad (void);			// the one shown into the track's sampler
	void PollMIDI (void);			// a USB MIDI device plugged in or out
	static void MIDIPacket (unsigned nCable, u8 *pPacket, unsigned nLength);	// (from an interrupt: queues the bytes)
	static void MIDIRemoved (CDevice *pDevice, void *pContext);
private:
	CActLED			m_ActLED;
	CKernelOptions		m_Options;
	CDeviceNameService	m_DeviceNameService;
	CSerialDevice		m_Serial;
	CExceptionHandler	m_ExceptionHandler;
	CInterruptSystem	m_Interrupt;
	CTimer			m_Timer;
	CCPUThrottle		m_CPUThrottle;
	CLogger			m_Logger;
	CEMMCDevice		m_EMMC;
	CUSBHCIDevice		m_USBHCI;
	boolean			m_bUSB;
	FATFS			m_FileSystem;
	boolean			m_bSD;			// the SD card mounted: projects can be saved and loaded
	int			m_nProject;		// 1..8: the project slot ! and @ save to and load from
	int			m_nSample;		// the file % and ^ show, in SD:/samples (-1 none yet)
	CI2SSoundBaseDevice	m_Sound;
	CPyokoCores		m_Cores;
#if PIN_NEXT_PRESET
	CGPIOPin		m_NextPin;
#endif
#if PIN_PLAY
	CGPIOPin		m_PlayPin;
#endif

	boolean			m_bPlaying;
	int			m_nSlot;		// 1..8: the track (slot) the keys edit
	int			m_nTrack;		// 0..9: the machine instance it plays (fl_trk_set's numbering - 1)
	int			m_nFxFocus;		// the track FX control '<' '>' change
	int			m_nStep;		// the step the step keys edit (0..63)
	int			m_nFxTarget;		// what the track FX keys edit: 0 the track, 1 / 2 bus 1 / 2
	int			m_nDrumVoice;		// 0..3: the drum voice they edit
	int			m_nExciter;		// track 7: the exciter k chose last (kExciter)
	int			m_nScene;
	int			m_nStyle[2];		// each osc440's style (chords / arp / bass) for when it is back on Euclid
	const char		*m_pSmpName[2];
	char			m_SmpName[2][32];	// the samples' names a project brought
#if DISPLAY_LINK
	CSPIMaster		m_SPI;
	CGPIOPin		m_Handshake;
#endif
	unsigned		m_nUiLast, m_nLinkLast, m_nLinkWait, m_nResyncAt;
	int			m_nLastBar;
	u64			m_nBusyTicks;
	unsigned		m_nLedOffAt;
	unsigned		m_nLastNext, m_nLastPlay;
	unsigned		m_nNextDebounce, m_nPlayDebounce;
};
