// The file of a save that the game makes by itself (WriteOwnSave in CardFiles.cpp): always the ninth slot, what stays when the card is full or the battery is empty, and never a save of the player
#include <dirent.h>
static bool gNoDots;	// the Vita does not name "." and ".."
static struct dirent *
ReadAsVita(DIR *d)
{
	struct dirent *e;
	do e = readdir(d); while(e && gNoDots && e->d_name[0] == '.' && (e->d_name[1] == 0 || (e->d_name[1] == '.' && e->d_name[2] == 0)));
	return e;
}
#define ReadDirectory ReadAsVita
#include "../../src/skel/CardFiles.cpp"
#include <utime.h>
#include <sys/resource.h>
#include <signal.h>
#undef assert
#include <map>
#include <string>
#define CHECK(x) do { if(!(x)){ fprintf(stderr, "auto_save: line %d: %s\n", __LINE__, #x); exit(1); } } while(0)

bool gRealTime = true;
uint64 gNow;
static int messages;
void PlatformLog(const char *, ...) { messages++; }
void PlatformSpend(uint64) {}

typedef std::map<std::string, std::string> Files;
static std::string dir;
enum { SIZE = 0x18000 };
static uint8 data[SIZE];

static Files Look()
{
	Files files;
	DIR *d = opendir(dir.c_str());
	while(dirent *e = readdir(d)) if(e->d_name[0] != '.'){
		FILE *f = fopen((dir + "/" + e->d_name).c_str(), "rb");
		std::string &s = files[e->d_name];
		char part[4096];
		for(size_t n; (n = fread(part, 1, sizeof(part), f)) > 0;) s.append(part, n);
		fclose(f);
	}
	closedir(d);
	return files;
}

static void Fill(const Files &files)
{
	for(const auto &f : Look()) unlink((dir + "/" + f.first).c_str());
	for(const auto &f : files){
		FILE *to = fopen((dir + "/" + f.first).c_str(), "wb");
		fwrite(f.second.data(), 1, f.second.size(), to);
		fclose(to);
	}
}

static int32 Save(const char *name, char fill)
{
	memset(data, fill, SIZE);
	CardOwnSave("/GAME", name, data, SIZE);
	WaitForOwnSave();
	return CardOwnSaveState();
}

int main()
{
	char root[] = "/tmp/auto_save_XXXXXX";
	CHECK(mkdtemp(root));
	snprintf(gRoot, sizeof(gRoot), "%s", root);
	dir = std::string(root) + "/GAME";
	CHECK(Save("Soldier", 'a') == OWNSAVE_NO_DIRECTORY);
	mkdir(dir.c_str(), 0755);
	CHECK(Save("Soldier", 'a') == OWNSAVE_NO_DIRECTORY);	// without its icon the game makes it anew
	Fill({ { "1 Soldier", "mine" } });
	CHECK(Save("Soldier", 'a') == OWNSAVE_FAILED);	// but not with a save in it: that would be deleted
	CHECK(Look() == (Files{ { "1 Soldier", "mine" } }));

	srand(1);
	const std::string a(SIZE, 'a'), b(SIZE, 'b');
	for(int32 k = 0; k < 400; k++){
		Files before{ { "icon.sys", "x" }, { "vcsicon.ico", "y" } };
		for(int32 i = 1; i <= 8; i++)
			if(rand() % 100 < (k % 4 == 0 ? 100 : 60)) before[std::to_string(i) + (rand() % 9 ? " Mine" : " AUTO of his own")] = std::string(1, '0' + i);
		const char *const names[] = { "", "9 AUTO Old one", "9 AUTO New one" };	// the last: the same mission again
		const std::string own = names[k % 3];
		if(!own.empty()) before[own] = a;
		Fill(before);
		const bool full = rand() % 3 == 0;
		rlimit limit{ full ? 30000u : RLIM_INFINITY, RLIM_INFINITY };
		signal(SIGXFSZ, SIG_IGN);
		setrlimit(RLIMIT_FSIZE, &limit);
		const int32 state = Save("New one", 'b');
		limit.rlim_cur = RLIM_INFINITY;
		setrlimit(RLIMIT_FSIZE, &limit);
		Files after = before;
		if(!full){
			after.erase(own);
			after["9 AUTO New one"] = b;
		}
		CHECK(state == (full ? OWNSAVE_FAILED : OWNSAVE_DONE));
		CHECK(Look() == after);
	}

	// the power goes at each moment of the writing: after the next start there is one whole save in the slot
	const std::string old = "9 AUTO Old one", fresh = "9 AUTO New one";
	const Files rest{ { "icon.sys", "x" }, { "1 Mine", "mine" } };
	const Files moments[] = {
		{ { old, a }, { fresh + ".new", b.substr(0, 1000) } }, { { old, a }, { fresh + ".new", b } }, { { old + ".old", a }, { fresh + ".new", b } },
		{ { old + ".old", a }, { fresh, b } }, { { fresh, b } } };
	for(int32 i = 0; i < 5; i++){
		Files files = rest, wanted = rest;
		files.insert(moments[i].begin(), moments[i].end());
		wanted.insert(i < 3 ? Files::value_type(old, a) : Files::value_type(fresh, b));
		Fill(files);
		CleanDirectory(dir.c_str(), true);
		CHECK(Look() == wanted);
	}

	// the game looks for saves from the 6th entry on: each is there, whether the system names "." and ".." or not
	const Files card{ { "GAME", "g" }, { "icon.sys", "x" }, { "vcsicon.ico", "y" } };
	for(int32 k = 0; k < 1024; k++){
		gNoDots = k & 1;
		Files files = card;
		for(int32 i = 1; i <= 9; i++)
			if((k >> i) & 1) files[std::to_string(i) + " Mine"] = "m";
		Fill(files);
		sceMcTblGetDir table[15];
		int result;
		sceMcGetDir(0, 0, "/GAME/*", 0, 15, table);
		sceMcSync(0, nil, &result);
		CHECK(result == (int)files.size() + 2);
		CHECK(strcmp((char*)table[0].EntryName, ".") == 0 && strcmp((char*)table[1].EntryName, "..") == 0);
		for(int32 i = 0, n = 5; i < 9; i++)
			if((k >> (i + 1)) & 1){
				CHECK(table[n++].EntryName[0] == '1' + i);
			}
	}
	// two saves in one slot, as such a card may have them: the newer one is shown, and both are replaced
	for(int32 k = 0; k < 2; k++){
		Files files = card;
		files["1 First"] = files["1 Second"] = files["2 Mine"] = "m";
		Fill(files);
		const char *const names[] = { "1 First", "1 Second" };
		const utimbuf old{ 1000, 1000 };
		utime((dir + "/" + names[!k]).c_str(), &old);
		sceMcTblGetDir table[15];
		int result;
		sceMcGetDir(0, 0, "/GAME/*", 0, 15, table);
		sceMcSync(0, nil, &result);
		CHECK(result == 7 && strcmp((char*)table[5].EntryName, names[k]) == 0 && table[6].EntryName[0] == '2');
		sceMcDelete(0, 0, (std::string("/GAME/") + names[k]).c_str());
		CardPicture();
		files = card;
		files["2 Mine"] = "m";
		CHECK(Look() == files);
	}

	// what the game writes goes into memory, and not past its end
	memset(data, 0, SIZE);
	CardCatch(data, 10);
	sceMcWrite(CARD_MEMORY, "abcdef", 6);
	CHECK(CardCaught() == 6 && memcmp(data, "abcdef", 7) == 0);
	sceMcWrite(CARD_MEMORY, "abcdef", 6);
	CHECK(CardCaught() == -1 && data[6] == 0);
	CardCatch(nil, 0);

	Fill({});
	rmdir(dir.c_str());
	rmdir(root);
	puts("Auto save: its slot, full card, lost power, saves of the player OK");
}
