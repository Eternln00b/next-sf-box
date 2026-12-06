//
// sound_core.cpp - envoi du son à la carte son, sur un cœur à part
//
#include "sound_core.h"
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <circle/logger.h>
#include <string.h>
#include "bgload.h"

static const char LogName[] = "sound";

CSoundCore::CSoundCore (CMemorySystem *pMemorySystem)
#ifdef ARM_ALLOW_MULTI_CORE
:	CMultiCoreSupport (pMemorySystem),
	m_nIn (0),
	m_nOut (0),
	m_bBusy (FALSE),
#else
:
#endif
	m_pDevice (0)
{
#ifndef ARM_ALLOW_MULTI_CORE
	(void) pMemorySystem;
#endif
}

unsigned CSoundCore::GetSoundCore (void)
{
#ifdef ARM_ALLOW_MULTI_CORE
	return 1;
#else
	return 0;
#endif
}

#ifndef ARM_ALLOW_MULTI_CORE

// ---- un seul cœur (Pi 1) : directement vers la carte son ------------------

boolean CSoundCore::Initialize (void)
{
	return TRUE;
}

void CSoundCore::SetDevice (CSoundBaseDevice *pDevice)
{
	m_pDevice = pDevice;
}

unsigned CSoundCore::GetQueuedFrames (unsigned nChannels)
{
	CSoundBaseDevice *pDevice = m_pDevice;

	(void) nChannels;
	return pDevice != 0 && pDevice->IsActive () ? pDevice->GetQueueFramesAvail () : 0;
}

int CSoundCore::Write (const void *pData, int nBytes)
{
	CSoundBaseDevice *pDevice = m_pDevice;

	if (pDevice == 0 || !pDevice->IsActive ())
	{
		return nBytes;
	}

	return pDevice->Write (pData, nBytes);
}

#else

// ---- multicœur (Pi 2 / 3) ------------------------------------------------

boolean CSoundCore::Initialize (void)
{
	CLogger::Get ()->Write (LogName, LogNotice, "sound on core 1, boxart on cores 2 and 3");

	return CMultiCoreSupport::Initialize ();
}

// Attente économe sur les cœurs 1 à 3 : WFE (le cœur dort) au lieu d'une
// boucle d'attente active. Le cœur est réveillé par SEV (le cœur 0 en envoie
// quand il a du travail pour lui) et, par sécurité, par le "flux
// d'événements" du compteur ARM : un événement toutes les ~0,85 ms
// (bit 13 du compteur à 19,2 MHz).
static void EnableEventStream (void)
{
	u32 nCntkctl;
	asm volatile ("mrc p15, 0, %0, c14, c1, 0" : "=r" (nCntkctl));
	nCntkctl &= ~(0xF << 4);
	nCntkctl |= (13 << 4) | (1 << 2);	// EVNTI = 13, EVNTEN = 1
	asm volatile ("mcr p15, 0, %0, c14, c1, 0" :: "r" (nCntkctl));
	InstructionSyncBarrier ();
}

void CSoundCore::Run (unsigned nCore)
{
	switch (nCore)
	{
	case 1:
		EnableEventStream ();
		SoundLoop ();		// ne revient pas
		break;

	case 2:
		EnableEventStream ();
		circle_core2_main ();	// jaquettes du frontend (bgload.c)
		break;

	case 3:
		EnableEventStream ();
		circle_core3_main ();	// préchargement des jaquettes voisines (bgload.c)
		break;

	default:
		break;
	}
}

void CSoundCore::SetDevice (CSoundBaseDevice *pDevice)
{
	// on retire d'abord l'ancienne carte, et on attend que le cœur 1 l'ait
	// lâchée : barrière entre l'écriture de m_pDevice et la lecture de
	// m_bBusy (le cœur 1 fait l'inverse)
	m_pDevice = 0;
	DataMemBarrier ();
	while (m_bBusy)
	{
		DataMemBarrier ();
	}

	m_nOut = m_nIn;			// échantillons en attente : jetés
	DataMemBarrier ();

	m_pDevice = pDevice;
	DataMemBarrier ();
}

// cœur 0 : en attente dans le tampon circulaire et dans la file de la carte
unsigned CSoundCore::GetQueuedFrames (unsigned nChannels)
{
	CSoundBaseDevice *pDevice = m_pDevice;
	unsigned nFrames;

	DataMemBarrier ();
	nFrames = (m_nIn - m_nOut) / (2 * (nChannels ? nChannels : 1));
	if (pDevice != 0 && pDevice->IsActive ())
	{
		nFrames += pDevice->GetQueueFramesAvail ();
	}

	return nFrames;
}

// cœur 0 : copie dans le tampon (ce qui ne tient pas est perdu, comme quand
// la file de la carte son est pleine sans le multicœur)
int CSoundCore::Write (const void *pData, int nBytes)
{
	const u8 *pSrc = (const u8 *) pData;
	unsigned nIn = m_nIn;
	unsigned nFree, nCount;

	DataMemBarrier ();
	nFree = RingSize - (nIn - m_nOut);
	nCount = (unsigned) nBytes < nFree ? (unsigned) nBytes : nFree;
	nCount &= ~3U;			// échantillons stéréo 16 bits entiers

	for (unsigned i = 0; i < nCount; )
	{
		unsigned nPos = (nIn + i) % RingSize;
		unsigned nChunk = RingSize - nPos;
		if (nChunk > nCount - i)
		{
			nChunk = nCount - i;
		}
		memcpy (&m_Ring[nPos], pSrc + i, nChunk);
		i += nChunk;
	}

	DataMemBarrier ();		// données écrites avant de les annoncer
	m_nIn = nIn + nCount;

	DataSyncBarrier ();
	asm volatile ("sev");		// réveille le cœur 1

	return nBytes;
}

// cœur 1 : passe le tampon à la carte son dès qu'elle a de la place
void CSoundCore::SoundLoop (void)
{
	for (;;)
	{
		m_bBusy = TRUE;
		DataMemBarrier ();

		CSoundBaseDevice *pDevice = m_pDevice;
		if (pDevice != 0 && pDevice->IsActive ())
		{
			unsigned nOut = m_nOut;
			unsigned nAvail = m_nIn - nOut;
			DataMemBarrier ();	// lire m_nIn avant les données

			while (nAvail > 0)
			{
				unsigned nPos = nOut % RingSize;
				unsigned nChunk = RingSize - nPos;
				if (nChunk > nAvail)
				{
					nChunk = nAvail;
				}

				int nWritten = pDevice->Write (&m_Ring[nPos], nChunk);
				if (nWritten <= 0)
				{
					break;	// file de la carte son pleine
				}

				nOut += nWritten;
				nAvail -= nWritten;
			}

			DataMemBarrier ();	// données lues avant de libérer la place
			m_nOut = nOut;
		}

		DataMemBarrier ();
		m_bBusy = FALSE;

		asm volatile ("wfe");	// dort jusqu'aux prochains échantillons
	}
}

#endif
