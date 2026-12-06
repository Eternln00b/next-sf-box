/*
 * main.cpp - point d'entrée Circle (même structure que les exemples de circle-stdlib)
 */
#include "kernel.h"
#include <circle/startup.h>

int main (void)
{
	// ne pas revenir ici : certains destructeurs utilisés dans CKernel
	// ne sont pas implémentés
	CKernel Kernel;
	if (!Kernel.Initialize ())
	{
		halt ();
		return EXIT_HALT;
	}

	CStdlibApp::TShutdownMode ShutdownMode = Kernel.Run ();

	Kernel.Cleanup ();

	switch (ShutdownMode)
	{
	case CStdlibApp::ShutdownReboot:
		reboot ();
		return EXIT_REBOOT;

	case CStdlibApp::ShutdownHalt:
	default:
		halt ();
		return EXIT_HALT;
	}
}
