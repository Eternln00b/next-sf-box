/*
 * kernel.cpp - noyau Circle (repris d'Advice OS) : Snes9x via libretro
 *
 * Initialise le matériel (carte SD, USB, son, affichage) puis lance
 * l'application (app_main.c). Fournit aussi les fonctions C de circle_os.h
 * utilisées par lr_host.c, browser.c, pad.c, vc4_video.c et ui.c.
 */
#include "kernel.h"
#include "vc4_video.h"
extern "C" int splash_show (void *pFB, unsigned nWidth, unsigned nHeight, unsigned nPitch);
#include <circle/machineinfo.h>
#include <circle/bcmwatchdog.h>
#include <circle/bcmpropertytags.h>
#include <string.h>

#include <circle/sound/hdmisoundbasedevice.h>
#include <circle/sound/pwmsoundbasedevice.h>
#include <circle/synchronize.h>
#include <string.h>

#define FB_DEFAULT_WIDTH	640
#define FB_DEFAULT_HEIGHT	480
#define SOUND_QUEUE_MS		100

static const char LogName[] = "snes9x";

CKernel *CKernel::s_pThis = 0;

CKernel::CKernel (void)
:	CStdlibApp ("snes9x"),
	m_CPUThrottle (CPUSpeedMaximum),
	m_Serial (&mInterrupt),				// envoi par interruption : printf() ne bloque pas
	m_Timer (&mInterrupt),
	m_Logger (mOptions.GetLogLevel (), &m_Timer),
	m_USBHCI (&mInterrupt, &m_Timer, TRUE),		// TRUE : plug-and-play
	m_EMMC (&mInterrupt, &m_Timer, &mActLED),
	m_pConsole (0),
	m_pScreen (0),
	m_bDebugScreen (false),
	m_bSplash (false),
	m_pFrameBuffer (0),
	m_pVCHIQ (0),
	m_bGPU (false),
	m_pSound (0),
	m_nSoundChannels (0),
	m_SoundCore (CMemorySystem::Get ())
{
	s_pThis = this;

	for (int i = 0; i < CIRCLE_MAX_PADS; i++)
	{
		m_pGamePad[i] = 0;
		m_bPadKnown[i] = false;
		memset ((void *) &m_PadState[i], 0, sizeof m_PadState[i]);
	}
}

// Diagnostic du démarrage : l'écran prend une couleur à chaque étape.
// Si le démarrage s'arrête, la couleur restée affichée indique l'étape en échec :
//   rouge   = port série / journal / horloge
//   orange  = carte SD (lecteur ou montage FAT)
//   jaune   = USB
//   vert    = console / bibliothèque C
//   bleu    = GPU (VCHIQ, EGL, OpenGL ES)
//   noir    = tout est prêt, l'application démarre
#define COLOR_RED	0xF800
#define COLOR_ORANGE	0xFC00
#define COLOR_YELLOW	0xFFE0
#define COLOR_GREEN	0x07E0
#define COLOR_BLUE	0x001F
#define COLOR_BLACK	0x0000

void CKernel::ShowStep (u16 nColor)
{
	if (m_pFrameBuffer == 0 || m_bDebugScreen || m_bSplash)
	{
		return;		// mode diagnostic : les messages ; écran de démarrage affiché
	}

	u16 *pBuffer = (u16 *) (uintptr) m_pFrameBuffer->GetBuffer ();
	unsigned nPixels = m_pFrameBuffer->GetSize () / 2;
	for (unsigned i = 0; i < nPixels; i++)
	{
		pBuffer[i] = nColor;
	}
}

bool CKernel::Initialize (void)
{
	if (!CStdlibApp::Initialize ())
	{
		return false;
	}

	// affichage en premier, pour voir le démarrage même si une étape échoue :
	// framebuffer RGB565, mis à l'échelle de l'écran par le firmware
	// mode diagnostic : "logdev=tty1" dans cmdline.txt affiche les messages de
	// Circle et de l'application (et les erreurs en cas de plantage) sur l'écran
	m_bDebugScreen = strcmp (mOptions.GetLogDevice (), "tty1") == 0;

	// taille : width= / height= de cmdline.txt ; sinon 640x480 en mode
	// diagnostic (texte lisible), et la résolution de l'écran en mode normal
	// (écran de démarrage net)
	unsigned nWidth  = mOptions.GetWidth ()  ? mOptions.GetWidth ()
						 : (m_bDebugScreen ? FB_DEFAULT_WIDTH : 0);
	unsigned nHeight = mOptions.GetHeight () ? mOptions.GetHeight ()
						 : (m_bDebugScreen ? FB_DEFAULT_HEIGHT : 0);
	if (m_bDebugScreen)
	{
		m_pScreen = new CScreenDevice (nWidth, nHeight);
		if (!m_pScreen->Initialize ())
		{
			return false;
		}
		m_pFrameBuffer = m_pScreen->GetFrameBuffer ();
	}
	else
	{
		m_pFrameBuffer = new CBcmFrameBuffer (nWidth, nHeight, 16);
		if (!m_pFrameBuffer->Initialize ())
		{
			delete m_pFrameBuffer;
			m_pFrameBuffer = 0;
			return false;	// écran multicolore du firmware : framebuffer impossible
		}
	}

	ShowStep (COLOR_RED);

	if (!m_Serial.Initialize (115200))
	{
		return false;
	}

	// journal : sur le périphérique de "logdev=" (cmdline.txt), sinon le port série
	CDevice *pTarget = mDeviceNameService.GetDevice (mOptions.GetLogDevice (), FALSE);
	if (pTarget == 0)
	{
		pTarget = &m_Serial;
	}

	if (!m_Logger.Initialize (pTarget))
	{
		return false;
	}

	if (!m_Timer.Initialize ())
	{
		return false;
	}

	// pleine vitesse du processeur (sinon le Pi reste au ralenti)
	m_CPUThrottle.SetSpeed (CPUSpeedMaximum);

	ShowStep (COLOR_ORANGE);

	// carte SD
	if (!m_EMMC.Initialize ())
	{
		return false;
	}

	if (f_mount (&m_FileSystem, "SD:", 1) != FR_OK)
	{
		m_Logger.Write (LogName, LogError, "Cannot mount SD:");
		return false;
	}

	// écran de démarrage (splash.png de l'habillage) : remplace les couleurs
	// suivantes, et reste affiché jusqu'à la première image du frontend
	if (m_pFrameBuffer != 0 && !m_bDebugScreen
	    && splash_show ((void *) (uintptr) m_pFrameBuffer->GetBuffer (),
			    m_pFrameBuffer->GetWidth (), m_pFrameBuffer->GetHeight (),
			    m_pFrameBuffer->GetPitch ()) == 0)
	{
		m_bSplash = true;
	}

	ShowStep (COLOR_YELLOW);

	// USB (manettes)
	if (!m_USBHCI.Initialize ())
	{
		return false;
	}

	ShowStep (COLOR_GREEN);

	// printf() -> port série (ou écran en mode diagnostic)
	m_pConsole = new CConsole (&m_Serial, m_bDebugScreen ? (CDevice *) m_pScreen : &m_Serial);
	if (!m_pConsole->Initialize ())
	{
		return false;
	}
	CGlueStdioInit (*m_pConsole);

	m_Logger.Write (LogName, LogNotice, "Framebuffer %ux%u, compile time: " __DATE__ " " __TIME__,
			m_pFrameBuffer->GetWidth (), m_pFrameBuffer->GetHeight ());

	// GPU : "gpu=0" dans cmdline.txt garde l'affichage logiciel de l'étape 1.
	// En mode diagnostic (logdev=tty1), l'image du GPU est réduite dans le
	// quart haut droit de l'écran : les messages restent lisibles à gauche.
	if (mOptions.GetAppOptionDecimal ("gpu", 1) != 0)
	{
		ShowStep (COLOR_BLUE);
		InitGPU ();
	}

	// cœurs 1 à 3 (Pi 2/3) : le son sur le cœur 1
	if (!m_SoundCore.Initialize ())
	{
		m_Logger.Write (LogName, LogError, "Cannot start secondary cores");
		return FALSE;
	}

	ShowStep (COLOR_BLACK);

	return true;
}

// VCHIQ (canal de messages entre l'ARM et le GPU), puis EGL/OpenGL ES.
// En cas d'échec, on reste sur le framebuffer simple (étape 1).
void CKernel::InitGPU (void)
{
	m_pVCHIQ = new CVCHIQDevice (CMemorySystem::Get (), &mInterrupt);
	if (!m_pVCHIQ->Initialize ())
	{
		m_Logger.Write (LogName, LogError, "VCHIQ init failed, using framebuffer");
		return;
	}

	vc4_video_debug_window (m_bDebugScreen);
	if (vc4_video_init () != 0)
	{
		m_Logger.Write (LogName, LogError, "GPU init failed, using framebuffer");
		return;
	}

	m_bGPU = true;
	m_Logger.Write (LogName, LogNotice, "GPU display %dx%d",
			vc4_video_width (), vc4_video_height ());
}

CStdlibApp::TShutdownMode CKernel::Run (void)
{
	static char arg0[] = "snes9x";
	static char *argv[] = { arg0, 0 };

	Poll ();		// première détection des périphériques USB

	// revient quand on choisit "Redémarrer" ou "Éteindre" dans le frontend
	// (icônes « Restart » / « Power off » de l'écran d'accueil)
	int nExit = app_main (1, argv);

	// la config et la SRAM sont déjà enregistrées (emu_finish) : on démonte
	// la carte SD pour être sûr que tout est écrit
	f_mount (0, "SD:", 0);

	if (nExit == CIRCLE_EXIT_HALT)
	{
		// arrêt complet, comme "poweroff" sous Linux : redémarrage par le
		// chien de garde sur la partition 63, que le firmware comprend comme
		// "rester arrêté". Processeur arrêté, HDMI coupé, USB sans courant
		// logique ; seule la LED rouge reste allumée (le Pi ne peut pas
		// couper son alimentation 5 V lui-même). Relier GPIO3 (broche 5) à
		// la masse le redémarre.
		m_Logger.Write (LogName, LogNotice, "Exit: power off");
		CTimer::SimpleMsDelay (100);		// laisse partir le message
		CBcmWatchdog Watchdog;
		Watchdog.Restart (CBcmWatchdog::PartitionHalt);
		return ShutdownHalt;			// pas atteint
	}

	m_Logger.Write (LogName, LogNotice, "Exit: rebooting");
	return ShutdownReboot;
}

// ---------------------------------------------------------------------------
// Tâches de fond : USB plug-and-play et détection des manettes
// ---------------------------------------------------------------------------

void CKernel::Poll (void)
{
	if (!m_USBHCI.UpdatePlugAndPlay ())
	{
		return;
	}

	for (unsigned i = 0; i < CIRCLE_MAX_PADS; i++)
	{
		if (m_pGamePad[i] != 0)
		{
			continue;
		}

		CUSBGamePadDevice *pPad = (CUSBGamePadDevice *)
			mDeviceNameService.GetDevice ("upad", i + 1, FALSE);
		if (pPad == 0)
		{
			continue;
		}

		m_bPadKnown[i] = (pPad->GetProperties () & GamePadPropertyIsKnown) != 0;

		const TGamePadState *pState = pPad->GetInitialState ();
		if (pState != 0)
		{
			memcpy ((void *) &m_PadState[i], pState, sizeof *pState);
		}

		m_pGamePad[i] = pPad;
		pPad->RegisterRemovedHandler (GamePadRemovedHandler, this);
		pPad->RegisterStatusHandler (GamePadStatusHandler);

		m_Logger.Write (LogName, LogNotice, "Gamepad %u connected (%s mapping)",
				i + 1, m_bPadKnown[i] ? "known" : "generic");
	}
}

void CKernel::GamePadStatusHandler (unsigned nDeviceIndex, const TGamePadState *pState)
{
	if (s_pThis == 0 || nDeviceIndex >= CIRCLE_MAX_PADS || pState == 0)
	{
		return;
	}

	memcpy ((void *) &s_pThis->m_PadState[nDeviceIndex], pState, sizeof *pState);
}

void CKernel::GamePadRemovedHandler (CDevice *pDevice, void *pContext)
{
	CKernel *pThis = (CKernel *) pContext;

	for (unsigned i = 0; i < CIRCLE_MAX_PADS; i++)
	{
		if (pThis->m_pGamePad[i] == (CUSBGamePadDevice *) pDevice)
		{
			pThis->m_pGamePad[i] = 0;
			memset ((void *) &pThis->m_PadState[i], 0, sizeof pThis->m_PadState[i]);
			CLogger::Get ()->Write (LogName, LogNotice, "Gamepad %u removed", i + 1);
		}
	}
}

static int AxisDir (const TGamePadState &s, int nAxis)
{
	if (nAxis >= s.naxes)
	{
		return 0;
	}

	int nMin = s.axes[nAxis].minimum, nMax = s.axes[nAxis].maximum;
	int nRange = nMax - nMin;
	if (nRange <= 0)
	{
		return 0;
	}

	int nValue = s.axes[nAxis].value - nMin;
	if (nValue < nRange / 4)	return -1;
	if (nValue > nRange * 3 / 4)	return 1;
	return 0;
}

void CKernel::GetPad (int nIndex, circle_pad *pPad)
{
	memset (pPad, 0, sizeof *pPad);
	if (nIndex < 0 || nIndex >= CIRCLE_MAX_PADS || m_pGamePad[nIndex] == 0)
	{
		return;
	}

	TGamePadState s;
	memcpy (&s, (const void *) &m_PadState[nIndex], sizeof s);

	pPad->connected = 1;
	pPad->known = m_bPadKnown[nIndex];
	pPad->buttons = s.buttons;

	if (pPad->known)
	{
		pPad->up    = !!(s.buttons & GamePadButtonUp);
		pPad->down  = !!(s.buttons & GamePadButtonDown);
		pPad->left  = !!(s.buttons & GamePadButtonLeft);
		pPad->right = !!(s.buttons & GamePadButtonRight);
	}

	// stick gauche (manettes connues) ou axes 0/1 (manettes génériques)
	int x = AxisDir (s, 0), y = AxisDir (s, 1);
	if (x < 0) pPad->left  = 1;
	if (x > 0) pPad->right = 1;
	if (y < 0) pPad->up    = 1;
	if (y > 0) pPad->down  = 1;

	// hat switch (croix des manettes génériques) : 0 = haut, puis sens horaire
	if (s.nhats > 0 && s.hats[0] >= 0 && s.hats[0] <= 7)
	{
		int h = s.hats[0];
		if (h == 7 || h == 0 || h == 1) pPad->up    = 1;
		if (h == 1 || h == 2 || h == 3) pPad->right = 1;
		if (h == 3 || h == 4 || h == 5) pPad->down  = 1;
		if (h == 5 || h == 6 || h == 7) pPad->left  = 1;
	}
}

// ---------------------------------------------------------------------------
// Son : HDMI par défaut, prise jack avec "snddevice=sndpwm" dans cmdline.txt
// ---------------------------------------------------------------------------

int CKernel::SoundStart (int nChannels)
{
	m_Logger.Write (LogName, LogNotice, "SoundStart: %d channel(s)", nChannels);

	if (m_pSound == 0)
	{
		if (strcmp (mOptions.GetSoundDevice (), "sndpwm") == 0)
		{
			m_pSound = new CPWMSoundBaseDevice (&mInterrupt, CIRCLE_SOUND_RATE, 2048);
		}
		else
		{
			m_pSound = new CHDMISoundBaseDevice (&mInterrupt, CIRCLE_SOUND_RATE);
		}

		if (!m_pSound->AllocateQueue (SOUND_QUEUE_MS))
		{
			m_Logger.Write (LogName, LogError, "Cannot allocate sound queue");
			delete m_pSound;
			m_pSound = 0;
			return -1;
		}
	}

	if (m_pSound->IsActive ())
	{
		if (m_nSoundChannels == (unsigned) nChannels)
		{
			return 0;
		}
		m_SoundCore.SetDevice (0);	// le cœur 1 lâche la carte son
		m_pSound->Cancel ();
	}

	m_nSoundChannels = nChannels;
	m_pSound->SetWriteFormat (SoundFormatSigned16, nChannels);

	if (!m_pSound->Start ())
	{
		m_Logger.Write (LogName, LogError, "Cannot start sound device");
		return -1;
	}

	m_SoundCore.SetDevice (m_pSound);
	m_Logger.Write (LogName, LogNotice, "SoundStart: ok");
	return 0;
}

void CKernel::SoundStop (void)
{
	// on laisse le périphérique tourner : la file se vide et devient du silence
}

int CKernel::SoundWrite (const void *pData, int nBytes)
{
	return m_SoundCore.Write (pData, nBytes);
}

unsigned CKernel::SoundQueued (void)
{
	return m_SoundCore.GetQueuedFrames (m_nSoundChannels);
}

// ---------------------------------------------------------------------------
// Fonctions C (circle_os.h)
// ---------------------------------------------------------------------------

extern "C" {

unsigned int circle_ticks_us (void)
{
	return CTimer::GetClockTicks ();
}

unsigned long long circle_ticks_us64 (void)
{
	return CTimer::GetClockTicks64 ();
}

void circle_sleep_us (unsigned int us)
{
	CScheduler::Get ()->usSleep (us);	// laisse tourner les tâches de VCHIQ
}

void circle_yield (void)
{
	CScheduler::Get ()->Yield ();
}

void circle_poll (void)
{
	CKernel::Get ()->Poll ();
	CScheduler::Get ()->Yield ();
}

int circle_gpu_active (void)
{
	return CKernel::Get ()->IsGPUActive ();
}

uint16_t *circle_fb_buffer (void)
{
	return (uint16_t *) (uintptr) CKernel::Get ()->GetFrameBuffer ()->GetBuffer ();
}

int circle_fb_width (void)
{
	return CKernel::Get ()->GetFrameBuffer ()->GetWidth ();
}

int circle_fb_height (void)
{
	return CKernel::Get ()->GetFrameBuffer ()->GetHeight ();
}

int circle_fb_pitch (void)
{
	return CKernel::Get ()->GetFrameBuffer ()->GetPitch () / 2;
}

void circle_fb_wait_vsync (void)
{
	CKernel::Get ()->GetFrameBuffer ()->WaitForVerticalSync ();
}

void circle_pad_get (int index, struct circle_pad *pad)
{
	CKernel::Get ()->GetPad (index, pad);
}

int circle_sound_start (int channels)
{
	return CKernel::Get ()->SoundStart (channels);
}

void circle_sound_stop (void)
{
	CKernel::Get ()->SoundStop ();
}

int circle_sound_write (const void *data, int bytes)
{
	return CKernel::Get ()->SoundWrite (data, bytes);
}

int circle_sound_queued (void)
{
	return (int) CKernel::Get ()->SoundQueued ();
}

void circle_cache_flush (void *start, void *end)
{
	uintptr nStart = (uintptr) start & ~(uintptr) 63;
	CleanAndInvalidateDataCacheRange (nStart, (uintptr) end - nStart);
	InvalidateInstructionCache ();
	DataSyncBarrier ();
	InstructionSyncBarrier ();
}

// numéro du cœur qui exécute l'appel (0 sans multicœur)
unsigned circle_this_core (void)
{
#ifdef ARM_ALLOW_MULTI_CORE
	return CMultiCoreSupport::ThisCore ();
#else
	return 0;
#endif
}

// nombre de cœurs utilisés par le programme
unsigned circle_cores_available (void)
{
#ifdef ARM_ALLOW_MULTI_CORE
	return CORES;
#else
	return 1;
#endif
}

static unsigned GetClockMHz (u32 nClockId)
{
	CBcmPropertyTags Tags;
	TPropertyTagClockRate Clock;

	Clock.nClockId = nClockId;
	if (!Tags.GetTag (PROPTAG_GET_CLOCK_RATE, &Clock, sizeof Clock, 4))
	{
		return 0;
	}
	return Clock.nRate / 1000000;
}

// informations sur le matériel (colonne "Infos" du frontend)
void circle_hw_info (struct circle_hw *pInfo)
{
	CMachineInfo *pMachine = CMachineInfo::Get ();
	CCPUThrottle *pThrottle = CCPUThrottle::Get ();

	memset (pInfo, 0, sizeof *pInfo);
	strncpy (pInfo->model, pMachine->GetMachineName (), sizeof pInfo->model - 1);

	// processeur : numéro de pièce du registre MIDR (identification ARM)
	u32 nMIDR;
	asm volatile ("mrc p15, 0, %0, c0, c0, 0" : "=r" (nMIDR));
	const char *pCPU;
	switch ((nMIDR >> 4) & 0xFFF)
	{
	case 0xB76:	pCPU = "ARM1176JZF-S";		break;	// Pi 1, Zero
	case 0xC07:	pCPU = "ARM Cortex-A7";		break;	// Pi 2
	case 0xD03:	pCPU = "ARM Cortex-A53";	break;	// Pi 3, Pi 2 v1.2
	case 0xD08:	pCPU = "ARM Cortex-A72";	break;	// Pi 4
	case 0xD0B:	pCPU = "ARM Cortex-A76";	break;	// Pi 5
	default:	pCPU = "ARM";			break;
	}
	strncpy (pInfo->cpu, pCPU, sizeof pInfo->cpu - 1);

	// puce (SoC) ; les modèles "+" du Pi 3 ont la révision B0 du BCM2837
	const char *pSoC = "";
	switch (pMachine->GetSoCType ())
	{
	case SoCTypeBCM2835:	pSoC = "BCM2835";	break;
	case SoCTypeBCM2836:	pSoC = "BCM2836";	break;
	case SoCTypeBCM2837:	pSoC = strchr (pInfo->model, '+') ? "BCM2837B0" : "BCM2837"; break;
	case SoCTypeBCM2711:	pSoC = "BCM2711";	break;
	case SoCTypeBCM2712:	pSoC = "BCM2712";	break;
	default:		break;
	}
	strncpy (pInfo->soc, pSoC, sizeof pInfo->soc - 1);
	pInfo->ram_mb = pMachine->GetRAMSize ();
	pInfo->arm_mem_mb = (unsigned) (CMemorySystem::Get ()->GetMemSize () >> 20);
	pInfo->cpu_mhz = pThrottle->GetClockRate () / 1000000;
	pInfo->cpu_max_mhz = pThrottle->GetMaxClockRate () / 1000000;
	pInfo->temp_c = pThrottle->GetTemperature ();
	pInfo->sound_core = CSoundCore::GetSoundCore ();

	// GPU et SDRAM (gpu_freq, sdram_freq, gpu_mem de config.txt)
	pInfo->gpu_core_mhz = GetClockMHz (CLOCK_ID_CORE);
	pInfo->gpu_v3d_mhz = GetClockMHz (5);		// V3D : le moteur 3D
	pInfo->sdram_mhz = GetClockMHz (8);		// SDRAM

	CBcmPropertyTags Tags;
	TPropertyTagMemory VCMem;
	if (Tags.GetTag (PROPTAG_GET_VC_MEMORY, &VCMem, sizeof VCMem))
	{
		pInfo->gpu_mem_mb = VCMem.nSize >> 20;
	}
}

} // extern "C"
