// What the game says while it saves, loads and deletes, for the Vita: the texts of the disc speak of the PlayStation 2, of MEMORY CARD slot 1 and of the controller, which are not to be pulled out.
// Here a saved game is a file in the folder of the game. Texts as in GraphicsRows.cpp, letters beyond ASCII as in Latin-1. Text.cpp asks here before it looks into the GXT file
#include "graphicsrows.h"
#include "../fakersl/gameside.h"

#ifdef VITA_ROWS
enum { LONGEST = 132 };

uint16*
FindVitaText(const char *key)
{
	static const struct { const char *keys[3], *english, *french, *german, *italian, *spanish; } texts[] = {
		{ { "FESZ_WR" },
			"Saving. Do not turn off the system or close the application.",
			"Sauvegarde en cours. N'\351teignez pas le syst\350me et ne fermez pas l'application.",
			"Speichert. Schalten Sie das System nicht aus und schlie\337en Sie die Anwendung nicht.",
			"Salvataggio in corso. Non spegnere il sistema e non chiudere l'applicazione.",
			"Guardando. No apagues el sistema ni cierres la aplicaci\363n." },
		{ { "FELD_WR" },
			"Loading. Do not turn off the system or close the application.",
			"Chargement en cours. N'\351teignez pas le syst\350me et ne fermez pas l'application.",
			"L\344dt. Schalten Sie das System nicht aus und schlie\337en Sie die Anwendung nicht.",
			"Caricamento in corso. Non spegnere il sistema e non chiudere l'applicazione.",
			"Cargando. No apagues el sistema ni cierres la aplicaci\363n." },
		{ { "FEDL_WR" },
			"Deleting. Do not turn off the system or close the application.",
			"Suppression en cours. N'\351teignez pas le syst\350me et ne fermez pas l'application.",
			"L\366scht. Schalten Sie das System nicht aus und schlie\337en Sie die Anwendung nicht.",
			"Cancellazione in corso. Non spegnere il sistema e non chiudere l'applicazione.",
			"Borrando. No apagues el sistema ni cierres la aplicaci\363n." },
		{ { "MCDNCK", "FES_CFM" },
			"Checking the saved games. Do not turn off the system or close the application.",
			"V\351rification des sauvegardes. N'\351teignez pas le syst\350me et ne fermez pas l'application.",
			"Spielst\344nde werden \374berpr\374ft. Schalten Sie das System nicht aus und schlie\337en Sie die Anwendung nicht.",
			"Controllo dei salvataggi. Non spegnere il sistema e non chiudere l'applicazione.",
			"Comprobando las partidas guardadas. No apagues el sistema ni cierres la aplicaci\363n." },
		{ { "FES_CMP" },
			"The game could not be saved. Please try again.",
			"La partie n'a pas pu \352tre sauvegard\351e. Veuillez r\351essayer.",
			"Das Spiel konnte nicht gespeichert werden. Bitte versuchen Sie es noch einmal.",
			"Impossibile salvare la partita. Riprova.",
			"No se ha podido guardar la partida. Int\351ntalo de nuevo." },
		{ { "FES_LCF" },
			"The saved game could not be loaded. Please try again.",
			"La sauvegarde n'a pas pu \352tre charg\351e. Veuillez r\351essayer.",
			"Der Spielstand konnte nicht geladen werden. Bitte versuchen Sie es noch einmal.",
			"Impossibile caricare il salvataggio. Riprova.",
			"No se ha podido cargar la partida. Int\351ntalo de nuevo." },
		{ { "FES_DEE" },
			"The saved game could not be deleted. Please try again.",
			"La sauvegarde n'a pas pu \352tre supprim\351e. Veuillez r\351essayer.",
			"Der Spielstand konnte nicht gel\366scht werden. Bitte versuchen Sie es noch einmal.",
			"Impossibile cancellare il salvataggio. Riprova.",
			"No se ha podido borrar la partida. Int\351ntalo de nuevo." },
		{ { "FES_LOE" },
			"The saved game could not be loaded. Now restarting game.",
			"La sauvegarde n'a pas pu \352tre charg\351e. Le jeu red\351marre.",
			"Der Spielstand konnte nicht geladen werden. Das Spiel wird neu gestartet.",
			"Impossibile caricare il salvataggio. Il gioco verr\340 riavviato.",
			"No se ha podido cargar la partida. El juego se reiniciar\341." },
		{ { "FES_LOQ" },
			"The saved game does not belong to this version of the game. Please try another one. Now restarting game.",
			"Cette sauvegarde n'est pas compatible avec cette version du jeu. Essayez-en une autre. Le jeu red\351marre.",
			"Dieser Spielstand passt nicht zu dieser Version des Spiels. Bitte versuchen Sie einen anderen. Das Spiel wird neu gestartet.",
			"Il salvataggio non \350 compatibile con questa versione del gioco. Provane un altro. Il gioco verr\340 riavviato.",
			"La partida no es compatible con esta versi\363n del juego. Prueba con otra. El juego se reiniciar\341." },
		{ { "FES_NOC", "FEM_NTH", "FEM_NTF" },
			"The saved games cannot be reached.",
			"Les sauvegardes sont inaccessibles.",
			"Auf die Spielst\344nde kann nicht zugegriffen werden.",
			"I salvataggi non sono accessibili.",
			"No se puede acceder a las partidas guardadas." },
		{ { "FESZ_FO", "SLONNF" },
			"The saved games cannot be reached. Do you wish to set up the folder for them now?",
			"Les sauvegardes sont inaccessibles. Voulez-vous cr\351er leur dossier maintenant ?",
			"Auf die Spielst\344nde kann nicht zugegriffen werden. M\366chten Sie den Ordner daf\374r jetzt anlegen?",
			"I salvataggi non sono accessibili. Vuoi creare ora la cartella?",
			"No se puede acceder a las partidas guardadas. \277Quieres crear la carpeta ahora?" },
		{ { "FESZ_FF", "SLONFM" },
			"The folder for the saved games could not be set up. Please try again.",
			"Le dossier des sauvegardes n'a pas pu \352tre cr\351\351. Veuillez r\351essayer.",
			"Der Ordner f\374r die Spielst\344nde konnte nicht angelegt werden. Bitte versuchen Sie es noch einmal.",
			"Impossibile creare la cartella dei salvataggi. Riprova.",
			"No se ha podido crear la carpeta de las partidas. Int\351ntalo de nuevo." },
		{ { "MCDNSP" },
			"The saved games cannot be reached and the game cannot be saved. Do you wish to start the game anyway?",
			"Les sauvegardes sont inaccessibles et la partie ne pourra pas \352tre sauvegard\351e. Voulez-vous quand m\352me commencer ?",
			"Auf die Spielst\344nde kann nicht zugegriffen werden, das Spiel kann nicht gespeichert werden. M\366chten Sie das Spiel trotzdem starten?",
			"I salvataggi non sono accessibili e la partita non potr\340 essere salvata. Vuoi iniziare comunque?",
			"No se puede acceder a las partidas guardadas y no se podr\341 guardar. \277Quieres empezar de todos modos?" },
		{ { "MCGNDP", "MCGNSP" },
			"There is not enough free space to save the game: 330 KB are needed. Do you wish to start the game anyway?",
			"Espace libre insuffisant pour sauvegarder : il faut 330 Ko. Voulez-vous quand m\352me commencer ?",
			"Zum Speichern ist nicht genug Platz frei: Es werden 330 KB ben\366tigt. M\366chten Sie das Spiel trotzdem starten?",
			"Spazio libero insufficiente per salvare: servono 330 KB. Vuoi iniziare comunque?",
			"No hay espacio libre suficiente para guardar: se necesitan 330 KB. \277Quieres empezar de todos modos?" },
		{ { "SLNSP", "SLONDR" },
			"There is not enough free space to save the game: 330 KB are needed.",
			"Espace libre insuffisant pour sauvegarder : il faut 330 Ko.",
			"Zum Speichern ist nicht genug Platz frei: Es werden 330 KB ben\366tigt.",
			"Spazio libero insufficiente per salvare: servono 330 KB.",
			"No hay espacio libre suficiente para guardar: se necesitan 330 KB." },
	};
	static uint16 text[ARRAY_SIZE(texts)][LONGEST];	// each has its place: a menu asks for several before it draws
	if(key[0] != 'F' && key[0] != 'M' && key[0] != 'S')
		return nil;
	for(const auto &t : texts)
		for(const char *k : t.keys){
			if(k == nil || strcmp(key, k) != 0)
				continue;
			const char *s = t.english;
			switch(GameLanguage()){
			case LANGUAGE_IS_FRENCH: s = t.french; break;
			case LANGUAGE_IS_GERMAN: s = t.german; break;
			case LANGUAGE_IS_ITALIAN: s = t.italian; break;
			case LANGUAGE_IS_SPANISH: s = t.spanish; break;
			default: break;
			}
			uint16 *to = text[&t - texts];
			uint32 i = 0;
			for(; s[i] && i < LONGEST - 1; i++)
				to[i] = GameLetter((uint8)s[i]);
			to[i] = 0;
			return to;
		}
	return nil;
}
#endif
