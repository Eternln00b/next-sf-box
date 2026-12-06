/*
 * kernel.h - noyau Circle (repris d'Advice OS) : Snes9x via libretro
 */
#ifndef _kernel_h
#define _kernel_h

#include <circle_stdlib_app.h>
#include <circle/bcmframebuffer.h>
#include <circle/screen.h>
#include <circle/cputhrottle.h>
#include <circle/sound/soundbasedevice.h>
#include <circle/usb/usbgamepad.h>
#include <circle/sched/scheduler.h>
#include <circle/memory.h>
#include <vc4/vchiq/vchiqdevice.h>
#include "sound_core.h"

#include "circle_os.h"

class CKernel : public CStdlibApp
{
public:
	CKernel (void);

	bool Initialize (void) override;
	TShutdownMode Run (void) override;

	// appelés depuis les fonctions C de circle_os.h
	static CKernel *Get (void)	{ return s_pThis; }

	void Poll (void);
	CBcmFrameBuffer *GetFrameBuffer (void)	{ return m_pFrameBuffer; }
	bool IsGPUActive (void)	const		{ return m_bGPU; }
	void GetPad (int nIndex, circle_pad *pPad);

	int  SoundStart (int nChannels);
	void SoundStop (void);
	int  SoundWrite (const void *pData, int nBytes);
	unsigned SoundQueued (void);

private:
	void ShowStep (u16 nColor);
	void InitGPU (void);

	static void GamePadStatusHandler (unsigned nDeviceIndex,
					  const TGamePadState *pState);
	static void GamePadRemovedHandler (CDevice *pDevice, void *pContext);

private:
	CCPUThrottle	m_CPUThrottle;
	CSerialDevice	m_Serial;
	CTimer		m_Timer;
	CLogger		m_Logger;
	CScheduler	m_Scheduler;	// tâches de fond de VCHIQ (lien avec le GPU)
	CUSBHCIDevice	m_USBHCI;
	CEMMCDevice	m_EMMC;
	FATFS		m_FileSystem;
	CConsole	*m_pConsole;
	CScreenDevice	*m_pScreen;	// mode diagnostic (logdev=tty1)
	bool		m_bDebugScreen;
	bool		m_bSplash;	// écran de démarrage affiché

	CBcmFrameBuffer	*m_pFrameBuffer;	// démarrage, mode diagnostic, et secours sans GPU
	CVCHIQDevice	*m_pVCHIQ;
	bool		m_bGPU;		// affichage par le GPU (vc4_video.c) actif
	CSoundBaseDevice *m_pSound;
	unsigned	m_nSoundChannels;
	CSoundCore	m_SoundCore;	// son sur le cœur 1 (Pi 2/3), direct sur Pi 1

	CUSBGamePadDevice * volatile m_pGamePad[CIRCLE_MAX_PADS];
	volatile TGamePadState	m_PadState[CIRCLE_MAX_PADS];
	volatile bool		m_bPadKnown[CIRCLE_MAX_PADS];

	static CKernel *s_pThis;
};

#endif
