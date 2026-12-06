//
// sound_core.h - envoi du son à la carte son, sur un cœur à part
//
// Pi 2 / 3 (Circle compilé avec ARM_ALLOW_MULTI_CORE) :
//   cœur 0 (émulation) --tampon circulaire--> cœur 1 --> carte son (HDMI/PWM)
//   Le cœur 0 ne fait plus que copier les échantillons dans le tampon ; le
//   cœur 1 les passe à la carte son dès qu'elle a de la place. Cœurs 2 et 3 :
//   jaquettes du frontend (bgload.c).
//
// Pi 1 (un seul cœur) : même interface, les échantillons vont directement
// à la carte son, comme avant.
//
#ifndef _sound_core_h
#define _sound_core_h

#include <circle/memory.h>
#include <circle/sound/soundbasedevice.h>
#include <circle/types.h>

#ifdef ARM_ALLOW_MULTI_CORE
#include <circle/multicore.h>
#endif

class CSoundCore
#ifdef ARM_ALLOW_MULTI_CORE
	: public CMultiCoreSupport
#endif
{
public:
	CSoundCore (CMemorySystem *pMemorySystem);

	// démarre les cœurs 1 à 3 (multicœur) ; sinon ne fait rien
	boolean Initialize (void);

	// carte son à alimenter (0 = aucune). Avant de changer de carte ou de
	// l'arrêter, on la retire : la fonction attend que le cœur 1 ne s'en
	// serve plus.
	void SetDevice (CSoundBaseDevice *pDevice);

	// depuis le cœur 0 : échantillons produits par l'émulateur
	int Write (const void *pData, int nBytes);

	// cœur 0 : échantillons (stéréo ou mono) en attente, tampon + carte son
	unsigned GetQueuedFrames (unsigned nChannels);

	// nombre de cœurs utilisés pour le son (affiché dans le frontend)
	static unsigned GetSoundCore (void);

#ifdef ARM_ALLOW_MULTI_CORE
	void Run (unsigned nCore);	// cœurs 1 à 3

private:
	void SoundLoop (void);

	// tampon circulaire un producteur (cœur 0) / un consommateur (cœur 1) :
	// m_nIn et m_nOut ne font qu'augmenter, chacun n'est écrit que par un cœur
	static const unsigned RingSize = 8192;	// ~40 ms en stéréo 16 bits à 48 kHz
	u8 m_Ring[RingSize];
	volatile unsigned m_nIn;
	volatile unsigned m_nOut;
	volatile boolean m_bBusy;		// le cœur 1 utilise la carte son
#endif

	CSoundBaseDevice * volatile m_pDevice;
};

#endif
