// What the PC program lets the player choose about the picture. The PS2 has nothing like it: rows and texts of the pages "GRAPHICS" and "PS2 GRAPHICS" for both games
#include "graphicsrows.h"
#include "../fakersl/gameside.h"
#include "psplook.h"
#include "../skel/pspfiles.h"

namespace film { bool HasPspTitles(); }	// skel/film/Film.cpp
void GetPictureSize(int32 scale, uint32 *width, uint32 *height);	// PictureManager.cpp

const sGraphicsPage gGraphicsPages[NUM_GRAPHICS_PAGES] = {
	{ "OWN_TIG", "OWN_GFX", {
		{ OWN_SHAPE, "OWN_SHP", { "OWN_SCR", "OWN_43" }, NUM_SETTINGS, false },
		{ OWN_RESOLUTION, "OWN_RES", { "OWN_R0", "OWN_R1", "OWN_R2" }, SETTING_SCALE, false },
		{ OWN_FRAMERATE, "OWN_FPS", { "OWN_30", "OWN_40", "OWN_60", "OWN_90", "OWN_120", "OWN_SCR" }, NUM_SETTINGS, false },
		{ OWN_SCALING, "OWN_SCL", { "OWN_SMO", "OWN_SHA" }, SETTING_SHARPSCALING, false },
		{ OWN_SHADERS, "OWN_SHD", { "OWN_CPL", "OWN_SIM" }, SETTING_SIMPLE, false },
	}, 5 },
	{ "OWN_TIT", "OWN_PS2", {
		{ OWN_PS2GRAPHICS, "OWN_PS2", { "FEM_OFF", "FEM_ON" }, SETTING_PS2GRAPHICS, false },
#ifndef VITA_ROWS	// they belong to the way of the picture into a window
		{ OWN_PS2RESOLUTION, "OWN_PRS", { "FEM_OFF", "OWN_448" }, SETTING_PS2RESOLUTION, true },
		{ OWN_SOFTENING, "OWN_SFT", { "FEM_OFF", "FEM_ON" }, SETTING_TVSOFTENING, true },
		{ OWN_COLOURS16, "OWN_DTH", { "FEM_OFF", "FEM_ON" }, SETTING_COLOURS16BIT, true },
#endif
		{ OWN_GLOW, "OWN_GLW", { "FEM_OFF", "OWN_P25", "OWN_P50", "OWN_P75", "OWN_P10", "OWN_P15" }, SETTING_GLOW, true },
		{ OWN_FILTER, "OWN_FLT", { "FEM_OFF", "FEM_ON" }, SETTING_COLOURFILTER, true },
#ifdef HAS_TRAILS
		{ OWN_TRAILS, "OWN_TRL", { "FEM_OFF", "FEM_ON" }, NUM_SETTINGS, true },
#endif
#ifdef VITA_ROWS
		{ OWN_LOOK, "OWN_LOO", { "OWN_SP2", "OWN_SPP" }, SETTING_PSPLOOK, false },
#endif
		{ OWN_LITTER, "OWN_LIT", { "FEM_OFF", "OWN_SP2", "OWN_SPP" }, SETTING_LITTER, false },
		{ OWN_ORIGINAL, nil, { "OWN_ORG" }, NUM_SETTINGS, false },
#if defined(HAS_TRAILS) && defined(VITA_ROWS)
	}, 7 },
#elif defined(HAS_TRAILS)
	}, 9 },
#elif defined(VITA_ROWS)
	}, 6 },
#else
	}, 8 },
#endif
};

#ifdef VITA_ROWS
const sGraphicsRow gDisplayRows[NUM_DISPLAY_ROWS] = {
	{ OWN_HUDSIZE, "OWN_HUD", { "OWN_P60", "OWN_P70", "OWN_P80", "OWN_P90", "OWN_P10", "OWN_P11", "OWN_P12" }, SETTING_HUDSIZE, false },
	{ OWN_PANEL, "OWN_RES", { "OWN_272", "OWN_448", "OWN_544" }, NUM_SETTINGS, false },
	{ OWN_FRAMERATE, "OWN_FPS", { "OWN_30", "OWN_40", "OWN_60" }, NUM_SETTINGS, false },
	{ OWN_CAMERA, "OWN_CAM", { "OWN_CM0", "OWN_CM1", "OWN_CM2" }, SETTING_NEWCAMERA, false },
	{ OWN_TITLES, "OWN_FIL", { "OWN_V2", "OWN_VP" }, SETTING_PSPTITLES, false },
	{ OWN_WEATHER, "OWN_WEA", { "OWN_CM0", "OWN_WE1" }, SETTING_LESSRAIN, false },
#ifndef TRACE_LAUNCHER	// that one has a panel of its own
	{ OWN_COUNTER, "OWN_CNT", { "FEM_OFF", "FEM_ON" }, SETTING_FPSCOUNTER, false },
#endif
};
const sGraphicsRow gAimingRow = { OWN_AIMING, "OWN_AIM", { "OWN_CM0", "OWN_AI1", "OWN_AI2" }, SETTING_AIMING, false };
const sGraphicsRow gTouchRow = { OWN_TOUCH, "OWN_TCH", { "FEM_OFF", "FEM_ON" }, SETTING_TOUCH, false };
#endif

const sGraphicsRow gAutoSaveRow = { OWN_AUTOSAVE, nil, { "OWN_AS0", "OWN_AS1" }, SETTING_AUTOSAVE, false };
const sGraphicsRow gSoundsRow = { OWN_SOUNDS, "OWN_SND", { "OWN_SN0", "OWN_SN1" }, SETTING_SOUNDFIXES, false };
const sGraphicsRow gCutContentRow = { OWN_CUTCONTENT, "OWN_CUT", { "FEM_OFF", "FEM_ON" }, SETTING_CUTCONTENT, false };
const sGraphicsRow gPspSoundsRow = { OWN_PSPSOUNDS, "OWN_PSN", { "FEM_OFF", "FEM_ON" }, SETTING_PSPSOUNDS, false };

const sGraphicsRow *
FindGraphicsRow(int32 id)
{
	if(id == OWN_AUTOSAVE)
		return &gAutoSaveRow;
	if(id == OWN_SOUNDS)
		return &gSoundsRow;
	if(id == OWN_CUTCONTENT)
		return &gCutContentRow;
	if(id == OWN_PSPSOUNDS)
		return &gPspSoundsRow;
#ifdef VITA_ROWS
	for(const sGraphicsRow &r : gDisplayRows)
		if(r.option == id)
			return &r;
	if(id == OWN_AIMING)
		return &gAimingRow;
	if(id == OWN_TOUCH)
		return &gTouchRow;
#endif
	for(const sGraphicsPage &p : gGraphicsPages)
		for(int32 i = 0; i < p.num; i++)
			if(p.rows[i].option == id)
				return &p.rows[i];
	return nil;
}

bool
IsRowDark(const sGraphicsRow &row)
{
	return row.needsPs2 && !GetSetting(SETTING_PS2GRAPHICS) || row.option == OWN_RESOLUTION && SettingPs2(SETTING_PS2RESOLUTION) ||
		row.option == OWN_TITLES && !film::HasPspTitles() || row.option == OWN_LOOK && !HasPspLook() || row.option == OWN_PSPSOUNDS && PspSampleTable() == nil ||
		row.option == OWN_CAMERA && !SettingHighRate() && !ReplaySingle();	// a picture for every tick, drawn with it
}

static const uint8 gGlowOrder[] = { 0, 2, 3, 4, 1, 5 };	// from none to the most: GlowPercent()

int32
GetOwnPreference(int32 id)
{
	switch(id){
	case OWN_GLOW:
		for(int32 i = 0; i < (int32)ARRAY_SIZE(gGlowOrder); i++)
			if(gGlowOrder[i] == GetSetting(SETTING_GLOW))
				return i;
		return 0;
	case OWN_FRAMERATE: return FrameRateIndex();
	case OWN_SHAPE: return !IsWideWanted();
	case OWN_PANEL: return (GetSetting(SETTING_PANEL) + 1) % 3;	// from the small one to the large one
	case OWN_LAYOUT: return GetSetting(SETTING_LAYOUT) ? GetSetting(SETTING_LAYOUT) - 1 : 0;
#ifdef HAS_TRAILS
	case OWN_TRAILS: return AreTrailsWanted();
#endif
	}
	const sGraphicsRow *r = FindGraphicsRow(id);
	return r && r->setting != NUM_SETTINGS ? GetSetting(r->setting) : 0;
}

void
SetOwnPreference(int32 id, int32 value)
{
	switch(id){
	case OWN_GLOW: SetSetting(SETTING_GLOW, gGlowOrder[value]); return;
	case OWN_FRAMERATE: SetFrameRateIndex(value); return;
	case OWN_SHAPE: SetWideWanted(!value); return;
	case OWN_PANEL: SetSetting(SETTING_PANEL, (value + 2) % 3); return;
	case OWN_LAYOUT: SetSetting(SETTING_LAYOUT, value + 1); return;
#ifdef HAS_TRAILS
	case OWN_TRAILS: SetTrailsWanted(value != 0); return;
#endif
	}
	const sGraphicsRow *r = FindGraphicsRow(id);
	if(r && r->setting != NUM_SETTINGS)
		SetSetting(r->setting, value);
}

// The picture of the PS2: all rows of its page. The other page stays as it is: how fast and in which shape the picture is shown has its own rows there
void
LikeTheOriginal()
{
	SetSetting(SETTING_PS2GRAPHICS, 1);
	SetSetting(SETTING_PS2RESOLUTION, 1);
	SetSetting(SETTING_PANEL, 0);
	SetSetting(SETTING_TVSOFTENING, 1);
	SetSetting(SETTING_COLOURS16BIT, 0);
	SetSetting(SETTING_GLOW, 1);
	SetSetting(SETTING_COLOURFILTER, 1);
	SetSetting(SETTING_PSPLOOK, 0);
	SetSetting(SETTING_LITTER, 1);
#ifdef HAS_TRAILS
	SetTrailsWanted(true);
#endif
}

// ----- the texts, which no GXT file has. Letters beyond ASCII as in Latin-1
uint16*
FindOwnText(const char *key)
{
	static const struct { const char *key, *english, *french, *german, *italian, *spanish; } texts[] = {	// nil: as in English
		{ "OWN_TIG", "Graphics", "Graphismes", "Grafik", "Grafica", "Imagen" }, { "OWN_TIT", "PS2 Graphics" },
		{ "OWN_GFX", "GRAPHICS", "GRAPHISMES", "GRAFIK", "GRAFICA", "GR\301FICOS" },
		{ "OWN_PS2", "PS2 GRAPHICS", "GRAPHISMES PS2", "PS2-GRAFIK", "GRAFICA PS2", "GR\301FICOS PS2" },
		{ "OWN_ORG", "LIKE THE ORIGINAL PS2", "COMME LA PS2 D'ORIGINE", "WIE DIE ORIGINALE PS2", "COME LA PS2 ORIGINALE", "COMO LA PS2 ORIGINAL" },
		{ "OWN_FPS", "FRAME RATE", "IMAGES PAR SECONDE", "BILDRATE", "IMMAGINI AL SECONDO", "IM\301GENES POR SEGUNDO" },
		{ "OWN_RES", "RESOLUTION", "RESOLUTION", "AUFL\326SUNG", "RISOLUZIONE", "RESOLUCI\323N" },
		{ "OWN_SHP", "SCREEN SHAPE", "FORMAT D'IMAGE", "BILDFORMAT", "FORMATO SCHERMO", "FORMATO DE PANTALLA" },
		{ "OWN_SCL", "SCALING", "MISE A L'ECHELLE", "SKALIERUNG", "SCALATURA", "ESCALADO" },
		{ "OWN_SHD", "SHADERS (NEXT START)", "SHADERS (AU REDEMARRAGE)", "SHADER (NACH NEUSTART)", "SHADER (AL RIAVVIO)", "SHADERS (AL REINICIAR)" },
		{ "OWN_CPL", "FULL", "COMPLETS", "VOLL", "COMPLETI", "COMPLETOS" },
		{ "OWN_SIM", "SIMPLE", "SIMPLES", "EINFACH", "SEMPLICI", "SIMPLES" },
		{ "OWN_SFT", "TV SOFTENING", "ADOUCISSEMENT TV", "TV-WEICHZEICHNER", "SFOCATURA TV", "SUAVIZADO DE TV" },
		{ "OWN_DTH", "16 BIT COLOURS", "COULEURS 16 BITS", "16-BIT-FARBEN", "COLORI A 16 BIT", "COLORES DE 16 BITS" },
		{ "OWN_GLW", "GLOW", "HALO LUMINEUX", "LEUCHTEN", "BAGLIORE", "RESPLANDOR" },
		{ "OWN_FLT", "COLOUR FILTER", "FILTRE DE COULEUR", "FARBFILTER", "FILTRO COLORE", "FILTRO DE COLOR" },
		{ "OWN_SCR", "SAME AS SCREEN", "COMME L'ECRAN", "WIE BILDSCHIRM", "COME LO SCHERMO", "COMO LA PANTALLA" },
		{ "OWN_PRS", "ORIGINAL RESOLUTION", "RESOLUTION D'ORIGINE", "ORIGINALAUFL\326SUNG", "RISOLUZIONE ORIGINALE", "RESOLUCI\323N ORIGINAL" },
		{ "OWN_TRL", "TRAILS", "TRAINEES", "NACHZIEHEN", "SCIE", "ESTELAS" },
		{ "OWN_SMO", "SMOOTH", "LISSE", "WEICH", "MORBIDA", "SUAVE" },
		{ "OWN_SHA", "SHARP", "NETTE", "SCHARF", "NITIDA", "N\315TIDO" },
		{ "OWN_CAM", "CAMERA", "CAMERA", "KAMERA", "VISUALE", "C\301MARA" },
		{ "OWN_CM0", "ORIGINAL", "ORIGINALE", "ORIGINAL", "ORIGINALE", "ORIGINAL" }, { "OWN_CM1", "NEW", "NOUVELLE", "NEU", "NUOVA", "NUEVA" }, { "OWN_CM2", "NEW, FAST", "NOUVELLE, RAPIDE", "NEU, SCHNELL", "NUOVA, VELOCE", "NUEVA, R\301PIDA" },
		{ "OWN_FIL", "OPENING TITLES", "GENERIQUE", "VORSPANN", "TITOLI DI TESTA", "T\315TULOS INICIALES" }, { "OWN_V2", "PS2 VERSION", "VERSION PS2", "PS2-FASSUNG", "VERSIONE PS2", "VERSI\323N PS2" },
		{ "OWN_LOO", "COLOURS", "COULEURS", "FARBEN", "COLORI", "COLORES" }, { "OWN_SP2", "PS2" }, { "OWN_SPP", "PSP" },
		{ "OWN_VP", "PSP VERSION", "VERSION PSP", "PSP-FASSUNG", "VERSIONE PSP", "VERSI\323N PSP" },
		{ "OWN_CNT", "FPS COUNTER", "COMPTEUR IPS", "BILDZ\304HLER", "CONTATORE FPS", "CONTADOR FPS" },
		{ "OWN_WEA", "WEATHER", "METEO", "WETTER", "METEO", "CLIMA" }, { "OWN_WE1", "LESS RAIN", "MOINS DE PLUIE", "WENIGER REGEN", "MENO PIOGGIA", "MENOS LLUVIA" },
		{ "OWN_SND", "ENGINES, GUNS", "MOTEURS, ARMES", "MOTOREN, WAFFEN", "MOTORI, ARMI", "MOTORES, ARMAS" }, { "OWN_SN0", "AS ON PS2", "COMME SUR PS2", "WIE AUF PS2", "COME SU PS2", "COMO EN PS2" },
		{ "OWN_SN1", "CORRECTED", "CORRIGES", "KORRIGIERT", "CORRETTI", "CORREGIDOS" },
		{ "OWN_CUT", "CUT CONTENT", "CONTENU COUPE", "ENTFERNTES", "CONTENUTI TAGLIATI", "CONTENIDO CORTADO" },
		{ "OWN_PSN", "PSP SOUNDS (NEXT START)", "SONS PSP (AU REDEMARRAGE)", "PSP-T\326NE (NACH NEUSTART)", "SUONI PSP (AL RIAVVIO)", "SONIDOS PSP (AL REINICIAR)" },
		{ "OWN_AIM", "AIMING", "VISEE", "ZIELEN", "MIRA", "PUNTER\315A" }, { "OWN_AI1", "FREE, ASSISTED", "LIBRE, ASSISTEE", "FREI, MIT HILFE", "LIBERA, ASSISTITA", "LIBRE, CON AYUDA" }, { "OWN_AI2", "FREE", "LIBRE", "FREI", "LIBERA", "LIBRE" },
		{ "OWN_LA", "SETUP A", "CONFIG. A", "KONFIG. A", "CONFIGURAZIONE A", "CONFIGURACI\323N A" }, { "OWN_LB", "SETUP B", "CONFIG. B", "KONFIG. B", "CONFIGURAZIONE B", "CONFIGURACI\323N B" },
		{ "OWN_LC", "SETUP C", "CONFIG. C", "KONFIG. C", "CONFIGURAZIONE C", "CONFIGURACI\323N C" },
		{ "OWN_KLE", " left", " \340 gauche", " links", " a sinistra", " a la izquierda" }, { "OWN_KRI", " right", " \340 droite", " rechts", " a destra", " a la derecha" },	// behind the name of a stick
		{ "OWN_KLO", "Look (with stick)", "Regarder (avec stick)", "Schauen (mit Stick)", "Visuale (con levetta)", "Mirar (con stick)" },
		{ "OWN_KFB", "Free Aim/Look behind", "Vis\351e libre/Derri\350re", "Man. Zielen/Nach hinten", "Mira libera/Indietro", "Punter\355a libre/Atr\341s" },
		{ "OWN_KSH", "Shoots to where you look", "Tire l\340 o\371 vous regardez", "Schuss in Blickrichtung", "Spara dove guardi", "Dispara hacia donde miras" },
		{ "OWN_KA0", "Helicopter, plane:", "H\351licopt\350re, avion:", "Hubschrauber, Flugzeug:", "Elicottero, aereo:", "Helic\363ptero, avi\363n:" },
		{ "OWN_KA1", "~X~ +    ~S~ -" }, { "OWN_KA2", "L / R: turn", "L / R: tourner", "L / R: drehen", "L / R: virare", "L / R: girar" },
		{ "OWN_AS0", "AUTO SAVE: OFF", "SAUVEGARDE AUTO : NON", "AUTOM. SPEICHERN: AUS", "SALVATAGGIO AUTOM.: NO", "AUTOGUARDADO: NO" },
		{ "OWN_AS1", "AUTO SAVE: ON", "SAUVEGARDE AUTO : OUI", "AUTOM. SPEICHERN: EIN", "SALVATAGGIO AUTOM.: S\314", "AUTOGUARDADO: S\315" },
		{ "OWN_ASN", "Auto Save Not Present", "Sauvegarde auto vide", "Autom. Spielstand leer", "Salvataggio autom. vuoto", "Autoguardado vac\355o" },
		{ "OWN_ASF", "Auto save has failed", "Sauvegarde auto : \351chec", "Autom. Speichern: Fehler", "Salvataggio: errore", "Autoguardado: error" },
		{ "OWN_HUD", "HUD SIZE", "TAILLE DE L'INTERFACE", "HUD-GR\326SSE", "DIMENSIONI HUD", "TAMA\321O DEL HUD" }, { "OWN_LIT", "STREET LITTER", "DETRITUS DANS LES RUES", "M\334LL AUF DEN STRASSEN", "RIFIUTI IN STRADA", "BASURA EN LAS CALLES" },
		{ "OWN_TCH", "TOUCH: MAP, WEAPON", "TACTILE : CARTE, ARME", "TOUCH: KARTE, WAFFE", "TOCCO: MAPPA, ARMA", "T\301CTIL: MAPA, ARMA" },
		{ "OWN_P25", "25%" }, { "OWN_P50", "50%" }, { "OWN_P60", "60%" }, { "OWN_P70", "70%" }, { "OWN_P75", "75%" }, { "OWN_P80", "80%" }, { "OWN_P90", "90%" }, { "OWN_P10", "100%" }, { "OWN_P11", "110%" }, { "OWN_P12", "120%" }, { "OWN_P15", "150%" },
		{ "OWN_544", "960 X 544" }, { "OWN_272", "480 X 272" }, { "OWN_43", "4:3" }, { "OWN_448", "640 X 448" }, { "OWN_R0", "" }, { "OWN_R1", "" }, { "OWN_R2", "" },	// R0 to R2: worked out for this window
		{ "OWN_30", "30" }, { "OWN_40", "40" }, { "OWN_60", "60" }, { "OWN_90", "90" }, { "OWN_120", "120" },
	};
	enum { LONGEST = 32 };
	static uint16 text[ARRAY_SIZE(texts)][LONGEST];	// each has its place: a menu asks for several before it draws
	const bool colon = strncmp(key, "own_", 4) == 0;	// the same with a colon behind it, as the menus have one after the name of each option
	if(!colon && strncmp(key, "OWN_", 4) != 0)
		return nil;
	for(const auto &t : texts){
		if(strcmp(key + 4, t.key + 4) != 0)
			continue;
		const char *s = nil;
		switch(GameLanguage()){
		case LANGUAGE_IS_FRENCH: s = t.french; break;
		case LANGUAGE_IS_GERMAN: s = t.german; break;
		case LANGUAGE_IS_ITALIAN: s = t.italian; break;
		case LANGUAGE_IS_SPANISH: s = t.spanish; break;
		default: break;
		}
		if(s == nil)
			s = t.english;
		char size[LONGEST];
		if(strncmp(t.key, "OWN_R", 5) == 0 && t.key[5] >= '0' && t.key[5] < '0' + NUM_SCALES){
			uint32 width, height;
			GetPictureSize(t.key[5] - '0', &width, &height);
			sprintf(size, "%u X %u", width, height);
			s = size;
		}
		uint16 *to = text[&t - texts];
		uint32 i = 0;
		for(; s[i] && i < LONGEST - 2; i++)
			to[i] = GameLetter((uint8)s[i]);
		if(colon)
			to[i++] = ':';
		to[i] = 0;
		return to;
	}
	return nil;
}
