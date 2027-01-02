// The pages "GRAPHICS" and "PS2 GRAPHICS", like that of reVC: what the PC program lets the player choose about the picture. The PS2 has nothing like it. The pages are files of the disc and stay as they are;
// (In this folder and not in fakersl: the game frees the rows, so they have to come from its heap.)
// ours take the place, the letters and the colours of their rows from the page for the display, which gets two rows that lead to them
#include "menupage.h"
#include "custommenuitems.h"
#include "memorycard.h"
#include "menuitem.h"
#include "menu.h"
#include "preferences.h"
#include "dmaudio.h"
#include "settings.h"
#include "menurows.h"

static const char DISPLAY[] = "DISPLAY_PAGE", LAST[] = "screen_pos_MI";

class cOwnMenuItem : public cMultiStateMenuItem { public:
	const sGraphicsRow *m_row;
	CRGBA m_bright, m_brightFocus;

	virtual void
	Update()
	{
		const bool dark = IsRowDark(*m_row);
		m_colour = m_bright;
		m_focusColour = m_brightFocus;
		if(dark){
			m_colour = CRGBA(m_bright.r / 3, m_bright.g / 3, m_bright.b / 3, m_bright.a);
			m_focusColour = CRGBA(m_brightFocus.r / 2, m_brightFocus.g / 2, m_brightFocus.b / 2, m_brightFocus.a);
		}
	}

	virtual void
	HandleInput(int32 input)
	{
		if(m_option == OWN_ORIGINAL && input == TRIGGER_OK_PRESSED){
			LikeTheOriginal();
			DMAudio.PlayFrontEndSound(0xC4, 0);
			cMenu::Instance()->GetPageWithFocus()->UpdateValues();
			return;
		}
		cMultiStateMenuItem::HandleInput(input);
	}
};

// ----- the pages
static void
CopyLook(cMultiStateMenuItem *to, const cMultiStateMenuItem *from)
{
	to->m_x = from->m_x;
	to->m_y = from->m_y;
	to->m_width = from->m_width;
	to->m_height = from->m_height;
	to->m_scale = from->m_scale;
	to->m_bVisible = from->m_bVisible;
	to->m_bLabel = from->m_bLabel;
	to->m_labelX = from->m_labelX;
	to->m_labelY = from->m_labelY;
	to->m_colour = from->m_colour;
	to->m_focusColour = from->m_focusColour;
	to->unk_58 = from->unk_58;
	to->m_fontScale = from->m_fontScale;
	to->m_justify = from->m_justify;
	to->unk_64 = from->unk_64;
	to->m_font = from->m_font;
}

static void
Go(cMenuItem *item, int32 input, int32 action, const char *target)
{
	item->AddAction(input, action, _STL::string(target), _STL::string(""));
}

static cMultiStateMenuItem *FindRow(cMenuPage *page, const char *name) { return MenuCast<cMultiStateMenuItem>(page->FindItem(_STL::string(name))); }

static const char *RowOfPage(int32 page) { return page == PAGE_GRAPHICS ? "graphics_MI" : "ps2_graphics_MI"; }
static const char *NameOfPage(int32 page) { return page == PAGE_GRAPHICS ? "GRAPHICS_PAGE" : "PS2_GRAPHICS_PAGE"; }

static void
RemoveRow(cMenuPage *page, const char *name)
{
	cMenuElement *e = page->FindItem(_STL::string(name));
	for(uint32 i = 0; e && i < page->m_items.size(); i++)
		if(page->m_items[i] == e){
			page->m_items.erase(page->m_items.begin() + i);
			delete e;
			return;
		}
}

static void
GoUpAndDown(cMenuItem *item, const char *up, const char *down)
{
	item->ClearActions(TRIGGER_UP_PRESSED);
	item->ClearActions(TRIGGER_DOWN_PRESSED);
	Go(item, TRIGGER_UP_PRESSED, ACTION_HIGHLIGHT_ELEMENT_BY_NAME, up);
	Go(item, TRIGGER_DOWN_PRESSED, ACTION_HIGHLIGHT_ELEMENT_BY_NAME, down);
}

// A row of ours, which looks like one of the game
static cOwnMenuItem *
MakeRow(const sGraphicsRow &r, const char *name, const cMultiStateMenuItem *like)
{
	enum { WIDTH = 220 };
	cOwnMenuItem *row = new cOwnMenuItem;
	CopyLook(row, like);
	row->m_row = &r;
	row->m_bright = row->m_colour;
	row->m_brightFocus = row->m_focusColour;
	row->m_name = _STL::string(name);
	row->m_option = r.option;
	if(r.label){
		row->m_width = WIDTH;
		char label[16];
		strcpy(label, r.label);
		memcpy(label, "own_", 4);	// with a colon, see FindOwnText
		row->m_label = _STL::string(label);
		Go(row, TRIGGER_LEFT_PRESSED, ACTION_PREV_MENU_STATE, name);
		Go(row, TRIGGER_RIGHT_PRESSED, ACTION_NEXT_MENU_STATE, name);
	}
	for(uint32 k = 0; k < ARRAY_SIZE(r.choices) && r.choices[k]; k++){
		row->m_choices.push_back(_STL::string(r.choices[k]));
		row->m_numChoices++;
	}
	return row;
}

#ifdef VITA_ROWS
// The page for the controls: our setups instead of those of the PS2, which need L2 and R2 (padlayouts.h), and below that the aiming
static void
AddControlRows(cMenuPage *page)
{
	enum { ROW = 13, NUM = 6, OWN = 2 };
	static const char *const rows[NUM] = { "Config_MI", "own_aiming", "own_touch", "Controller_Display_MI", "Invert_MI", "VibrationMode" };
	cMultiStateMenuItem *setup = FindRow(page, rows[0]);
	if(setup == nil)
		return;
	setup->m_option = OWN_LAYOUT;
	setup->m_choices.erase_elements();
	setup->m_choices.push_back(_STL::string("OWN_LA"));
	setup->m_choices.push_back(_STL::string("OWN_LB"));
	setup->m_choices.push_back(_STL::string("OWN_LC"));
	setup->m_numChoices = 3;
	for(int32 i = 1 + OWN; i < NUM; i++)
		if(page->FindItem(_STL::string(rows[i])) == nil)
			return;
	static const sGraphicsRow *const own[OWN] = { &gAimingRow, &gTouchRow };
	for(int32 i = 0; i < OWN; i++){
		cOwnMenuItem *row = MakeRow(*own[i], rows[1 + i], setup);
		row->m_width = setup->m_width;
		row->m_y = setup->m_y - ROW * (OWN - 1 - i);
		Go(row, TRIGGER_CANCEL_PRESSED, ACTION_FOCUS_TO_MASTER_PAGE, "");
		page->AddItem(row);
	}
	setup->m_y -= ROW * OWN;	// the title stands beside
	for(int32 i = 0; i < NUM; i++)
		GoUpAndDown(MenuCast<cMenuItem>(page->FindItem(_STL::string(rows[i]))), rows[(i + NUM - 1) % NUM], rows[(i + 1) % NUM]);
}
#endif

// The page for the sound: three rows above the name of the station, and the three rows of the game move up to make room
static void
AddSoundsRow(cMenuPage *page)
{
	enum { NUM = 7, OWN = 4 };
	static const char *const rows[NUM] = { "RADIO_STATION_MI", "Music_Volume_MI", "Sfx_Volume_MI", "MONO_STEREO", "own_sounds", "own_cut", "own_pspsounds" };
	static const sGraphicsRow *const own[NUM - OWN] = { &gSoundsRow, &gCutContentRow, &gPspSoundsRow };
	cMultiStateMenuItem *last = FindRow(page, rows[OWN - 1]);
	for(int32 i = 0; i < OWN; i++)
		if(page->FindItem(_STL::string(rows[i])) == nil)
			return;
	if(last == nil)
		return;
	cMenuItem *first = MenuCast<cMenuItem>(page->FindItem(_STL::string(rows[1])));
	enum { LOWER = 6 };	// as far from the name of the station as from each other
	const int32 top = first->m_y - (last->m_y - first->m_y) * 3 / 8, bottom = last->m_y + LOWER;
	for(int32 i = OWN; i < NUM; i++){
		cOwnMenuItem *row = MakeRow(*own[i - OWN], rows[i], last);
		row->m_width = last->m_width;
		row->m_y = top + (bottom - top) * (i - 1) / (NUM - 2);
		Go(row, TRIGGER_CANCEL_PRESSED, ACTION_FOCUS_TO_MASTER_PAGE, "");
		page->AddItem(row);
	}
	for(int32 i = 1; i < OWN; i++)
		MenuCast<cMenuItem>(page->FindItem(_STL::string(rows[i])))->m_y = top + (bottom - top) * (i - 1) / (NUM - 2);
	for(int32 i = 0; i < NUM; i++)
		GoUpAndDown(MenuCast<cMenuItem>(page->FindItem(_STL::string(rows[i]))), rows[(i + NUM - 1) % NUM], rows[(i + 1) % NUM]);
}

// The page for loading: below its three rows
static void
AddAutoSaveRow(cMenuPage *page)
{
	enum { ROW = 20, NUM = 4 };
	static const char *const rows[NUM] = { "LoadGame_MI", "NewGame_MI", "DeleteGame_MI", "own_autosave" };
	for(int32 i = 0; i < NUM - 1; i++)
		if(FindRow(page, rows[i]) == nil)
			return;
	const cMultiStateMenuItem *last = FindRow(page, rows[NUM - 2]);
	cOwnMenuItem *row = MakeRow(gAutoSaveRow, rows[NUM - 1], last);
	row->m_y = last->m_y + ROW;
	Go(row, TRIGGER_LEFT_PRESSED, ACTION_PREV_MENU_STATE, rows[NUM - 1]);
	Go(row, TRIGGER_RIGHT_PRESSED, ACTION_NEXT_MENU_STATE, rows[NUM - 1]);
	Go(row, TRIGGER_OK_PRESSED, ACTION_NEXT_MENU_STATE, rows[NUM - 1]);
	Go(row, TRIGGER_CANCEL_PRESSED, ACTION_FOCUS_TO_MASTER_PAGE, "");
	page->AddItem(row);
	for(int32 i = 0; i < NUM; i++)
		GoUpAndDown(FindRow(page, rows[i]), rows[(i + NUM - 1) % NUM], rows[(i + 1) % NUM]);
}

// The lists for loading and deleting: the slot of the auto save below the eight of the player
static void
AddAutoSaveSlot(cMenuPage *page, const char *question)
{
	enum { LAST_Y = 173 };	// the row behind it, "Cancel", is at 186
	static const char NAME[] = "SaveSlot9";
	cMenuItem *slots[MAX_SLOTS];
	char name[] = "SaveSlot1";
	for(int32 i = 0; i < MAX_SLOTS - 1; i++, name[8]++)
		if((slots[i] = MenuCast<cMenuItem>(page->FindItem(_STL::string(name)))) == nil)
			return;
	cMenuItem *cancel = MenuCast<cMenuItem>(page->FindItem(_STL::string("Cancel"))), *like = slots[MAX_SLOTS - 2];
	if(cancel == nil)
		return;
	cMenuItem *slot = slots[MAX_SLOTS - 1] = new cSaveSlotMenuItem(MAX_SLOTS);
	slot->m_name = _STL::string(NAME);
	slot->m_x = like->m_x;
	slot->m_width = like->m_width;
	slot->m_height = like->m_height;
	slot->m_scale = like->m_scale;
	slot->m_bVisible = like->m_bVisible;
	slot->m_colour = like->m_colour;
	slot->m_focusColour = like->m_focusColour;
	slot->unk_58 = like->unk_58;
	slot->m_fontScale = like->m_fontScale;
	slot->m_justify = like->m_justify;
	slot->unk_64 = like->unk_64;
	slot->m_font = like->m_font;
	Go(slot, TRIGGER_OK_PRESSED, ACTION_SET_ACTIVE_PAGE_IF_SLOT_VALID, question);
	Go(slot, TRIGGER_CANCEL_PRESSED, ACTION_SET_ACTIVE_PAGE, "LOAD_PAGE");
	page->AddItem(slot);
	const int32 top = slots[0]->m_y;
	for(int32 i = 0; i < MAX_SLOTS; i++)
		slots[i]->m_y = top + ((LAST_Y - top) * i + (MAX_SLOTS - 1) / 2) / (MAX_SLOTS - 1);
	GoUpAndDown(like, "SaveSlot7", NAME);
	GoUpAndDown(slot, "SaveSlot8", "Cancel");
	GoUpAndDown(cancel, NAME, "SaveSlot1");
}

// Rows that lead to our pages. Those of the game for the wide screen and the trails are in these pages, so they go. The first and the last row stay where they were.
// The Vita: what it has of the page "GRAPHICS" stands here itself
void
AddOwnRows(cMenuPage *page)
{
#ifdef VITA_ROWS
	static const char *const rows[] = { "Brightness_MI", "Subtitles_MI", "RADAR_MODE_MI", "HUD_MODE_MI", "own_display_0", "own_display_1", "own_display_2", "own_display_3", "own_display_4", "own_display_5",
#ifndef TRACE_LAUNCHER
		"own_display_6",
#endif
		RowOfPage(PAGE_PS2GRAPHICS) };	// not LAST, the position of the picture: this screen shows all of it
	enum { FIRST_PAGE = PAGE_PS2GRAPHICS };
#else
	static const char *const rows[] = { "Brightness_MI", "Subtitles_MI", "RADAR_MODE_MI", "HUD_MODE_MI", RowOfPage(PAGE_GRAPHICS), RowOfPage(PAGE_PS2GRAPHICS), LAST };
	enum { FIRST_PAGE = PAGE_GRAPHICS };
#endif
	enum { NUM_KEPT = 4, NUM = ARRAY_SIZE(rows) };
#ifdef VITA_ROWS
	if(strncmp(page->m_name.c_str(), "CONTROLS_PAGE", 13) == 0)
		AddControlRows(page);
#endif
	if(strcmp(page->m_name.c_str(), "LOAD_PAGE") == 0)
		AddAutoSaveRow(page);
	if(strcmp(page->m_name.c_str(), "AUDIO_PAGE") == 0)
		AddSoundsRow(page);
	if(strcmp(page->m_name.c_str(), "LOAD_GAME_SLOT_PAGE") == 0)
		AddAutoSaveSlot(page, "YESNO_LOAD_GAME_PAGE");
	if(strcmp(page->m_name.c_str(), "DELETE_GAME_SLOT_PAGE") == 0)
		AddAutoSaveSlot(page, "YESNO_DELETE_GAME_PAGE");
	if(strcmp(page->m_name.c_str(), DISPLAY) != 0)
		return;
	const cMultiStateMenuItem *last = FindRow(page, LAST);
	for(int32 i = 0; i < NUM_KEPT; i++)
		if(page->FindItem(_STL::string(rows[i])) == nil)
			return;
	if(last == nil)
		return;
	for(int32 i = FIRST_PAGE; i < NUM_GRAPHICS_PAGES; i++){
		cMultiStateMenuItem *entry = new cMultiStateMenuItem;
		CopyLook(entry, last);
		entry->m_name = _STL::string(RowOfPage(i));
		entry->m_numChoices = 1;
		entry->m_choices.push_back(_STL::string(gGraphicsPages[i].entry));
		Go(entry, TRIGGER_OK_PRESSED, ACTION_SET_ACTIVE_PAGE, NameOfPage(i));
		Go(entry, TRIGGER_CANCEL_PRESSED, ACTION_FOCUS_TO_MASTER_PAGE, "");
		page->AddItem(entry);
	}
#ifdef VITA_ROWS
	static_assert(NUM == NUM_KEPT + NUM_DISPLAY_ROWS + 1, "a name for each row");
	for(int32 i = 0; i < NUM_DISPLAY_ROWS; i++){
		cOwnMenuItem *row = MakeRow(gDisplayRows[i], rows[NUM_KEPT + i], FindRow(page, "Subtitles_MI"));
		Go(row, TRIGGER_CANCEL_PRESSED, ACTION_FOCUS_TO_MASTER_PAGE, "");
		page->AddItem(row);
	}
#endif
	RemoveRow(page, "wide_scr_MI");
	RemoveRow(page, "Trails_MI");
	const int32 top = page->FindItem(_STL::string(rows[0]))->m_y, height = last->m_y - top;
#ifdef VITA_ROWS
	RemoveRow(page, LAST);
#endif
	for(int32 i = 0; i < NUM; i++)
		if(cMenuItem *e = MenuCast<cMenuItem>(page->FindItem(_STL::string(rows[i])))){
			e->m_y = top + (height * i + (NUM - 1) / 2) / (NUM - 1);
			GoUpAndDown(e, rows[(i + NUM - 1) % NUM], rows[(i + 1) % NUM]);
		}
}

static const char *
RowName(int32 page, int32 i)
{
	static char names[NUM_GRAPHICS_PAGES][MAX_GRAPHICS_ROWS][16];
	char *name = names[page][i];
	if(name[0] == 0)
		sprintf(name, "own_row_%d_%d", page, i);
	return name;
}

cMenuPage *
MakeOwnPage(int32 which)
{
	enum { TOP = 44, BOTTOM = 192 };
	const sGraphicsPage &g = gGraphicsPages[which];
	cMenuPage *page = new cMenuPage("DspPg_US");
	// one word in the middle: the row that leads here. Not LAST, which the Vita does not have
	cMultiStateMenuItem *normal = FindRow(page, "Subtitles_MI"), *centred = FindRow(page, RowOfPage(which)), *title = FindRow(page, "UnNamed Asset4");
	if(normal == nil || centred == nil || title == nil){
		delete page;
		return nil;
	}
	cOwnMenuItem *rows[MAX_GRAPHICS_ROWS];
	for(int32 i = 0; i < g.num; i++){
		const sGraphicsRow &r = g.rows[i];
		cOwnMenuItem *row = rows[i] = MakeRow(r, RowName(which, i), r.label ? normal : centred);
		row->m_y = TOP + (BOTTOM - TOP) * i / (g.num - 1);
		GoUpAndDown(row, RowName(which, (i + g.num - 1) % g.num), RowName(which, (i + 1) % g.num));
		Go(row, TRIGGER_CANCEL_PRESSED, ACTION_SET_ACTIVE_PAGE, DISPLAY);
		Go(row, TRIGGER_CANCEL_PRESSED, ACTION_HIGHLIGHT_ELEMENT_BY_NAME, RowOfPage(which));
	}
	title->SetChoice(0, _STL::string(g.title));
	title->m_width = 2 * title->m_width;	// two words
	// the background and the title stay. In place: this vector has no operator= of its own
	uint32 kept = 0;
	for(uint32 i = 0; i < page->m_items.size(); i++){
		cMenuElement *e = page->m_items[i];
		if(e == title || MenuCast<cImageMenuItem>(e))
			page->m_items[kept++] = e;
		else
			delete e;
	}
	page->m_items.erase(page->m_items.begin() + kept, page->m_items.end());
	for(int32 i = 0; i < g.num; i++)
		page->AddItem(rows[i]);
	page->m_name = _STL::string(NameOfPage(which));
	page->m_firstItem = _STL::string(RowName(which, 0));
	return page;
}
