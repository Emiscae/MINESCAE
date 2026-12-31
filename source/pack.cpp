#include <dirent.h>
#include <sys/stat.h>
#include <fat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

#include "pack.h"
#include "settings.h"

bool g_fastGraphics = false;

#ifndef PACK_ROOT
#define PACK_ROOT "/minescae"
#endif

namespace {

char s_status[48] = "Pack: built-in";

// Item 0 é sempre "Default" (caminho vazio).
struct List {
    char path[24][96];
    char name[24][18];
    int count = 1, selected = 0;
};
List s_packs, s_skins;
bool s_card = false;

void add(List& list, const char* path, const char* name) {
    if (list.count >= 24 || strlen(path) >= sizeof(list.path[0])) return;
    strcpy(list.path[list.count], path);
    snprintf(list.name[list.count], sizeof(list.name[0]), "%s", name);
    char* dot = strrchr(list.name[list.count], '.');
    if (dot) *dot = 0;
    list.count++;
}

bool endsWith(const char* text, const char* end) {
    const int n = (int)strlen(text), e = (int)strlen(end);
    return n > e && strcasecmp(text + n - e, end) == 0;
}

int byName(const void* a, const void* b) { return strcasecmp((const char*)a, (const char*)b); }

// Acrescenta, em ordem alfabética, o que há em dir: arquivos com a extensão e,
// se folders, também as subpastas.
void scan(List& list, const char* dir, const char* extension, bool folders) {
    static char names[24][64];
    int found = 0;
    if (DIR* d = opendir(dir)) {
        while (dirent* entry = readdir(d)) {
            const char* n = entry->d_name;
            if (n[0] == '.' || strlen(n) >= 64 || found >= 24) continue;
            if (endsWith(n, extension) || (folders && entry->d_type == DT_DIR)) strcpy(names[found++], n);
        }
        closedir(d);
    }
    qsort(names, found, sizeof(names[0]), byName);
    for (int i = 0; i < found; i++) {
        char path[160];
        snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        add(list, path, names[i]);
    }
}

void select(List& list, const char* path) {
    for (int i = 0; i < list.count; i++)
        if (strcmp(list.path[i], path) == 0) list.selected = i;
}

inline uint32_t le16(const uint8_t* p) { return p[0] | (p[1] << 8); }
inline uint32_t le32(const uint8_t* p) { return le16(p) | (le16(p + 2) << 16); }

// ---- arquivos -------------------------------------------------------------

uint8_t* readFile(const char* path, int* size) {
    FILE* f = fopen(path, "rb");
    if (!f) return nullptr;
    fseek(f, 0, SEEK_END);
    const long length = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* data = (length > 0 && length < 512 * 1024) ? (uint8_t*)malloc(length) : nullptr;
    if (data && fread(data, 1, length, f) != (size_t)length) { free(data); data = nullptr; }
    fclose(f);
    if (data) *size = (int)length;
    return data;
}

// O nome do zip é `wanted`, na raiz ou dentro de alguma pasta?
bool matches(const char* name, int length, const char* wanted) {
    const int w = (int)strlen(wanted);
    if (length < w || strncasecmp(name + length - w, wanted, w) != 0) return false;
    return (length == w || name[length - w - 1] == '/') && !strstr(name, "__MACOSX");
}

// Extrai um arquivo do zip lendo só o índice e a entrada pedida.
uint8_t* readZip(const char* zipPath, const char* wanted, int* size) {
    FILE* f = fopen(zipPath, "rb");
    if (!f) return nullptr;
    uint8_t* result = nullptr;
    uint8_t* directory = nullptr;
    do {
        fseek(f, 0, SEEK_END);
        const long length = ftell(f);
        const long tail = length < 2048 ? length : 2048;      // fim do índice (+ comentário)
        static uint8_t end[2048];                             // fora da pilha
        fseek(f, length - tail, SEEK_SET);
        if (fread(end, 1, tail, f) != (size_t)tail) break;
        long e = tail - 22;
        while (e >= 0 && le32(end + e) != 0x06054b50) e--;
        if (e < 0) break;
        const uint32_t count = le16(end + e + 10), dirSize = le32(end + e + 12), dirAt = le32(end + e + 16);
        if (dirSize > 256 * 1024) break;
        directory = (uint8_t*)malloc(dirSize);
        fseek(f, dirAt, SEEK_SET);
        if (!directory || fread(directory, 1, dirSize, f) != dirSize) break;

        const uint8_t* p = directory;
        for (uint32_t i = 0; i < count && p + 46 <= directory + dirSize; i++) {
            const uint32_t method = le16(p + 10), packed = le32(p + 20), plain = le32(p + 24);
            const uint32_t nameLength = le16(p + 28), offset = le32(p + 42);
            char name[256];
            const uint32_t n = nameLength < 255 ? nameLength : 255;
            memcpy(name, p + 46, n);
            name[n] = 0;
            p += 46 + nameLength + le16(p + 30) + le16(p + 32);
            if (!matches(name, n, wanted) || plain > 512 * 1024 || packed > 512 * 1024) continue;

            uint8_t local[30];
            fseek(f, offset, SEEK_SET);
            if (fread(local, 1, 30, f) != 30) break;
            fseek(f, offset + 30 + le16(local + 26) + le16(local + 28), SEEK_SET);
            uint8_t* input = (uint8_t*)malloc(packed ? packed : 1);
            if (!input || fread(input, 1, packed, f) != packed) { free(input); break; }
            if (method == 0) {
                result = input;
                *size = (int)packed;
            } else {
                if (method == 8) result = (uint8_t*)malloc(plain ? plain : 1);
                if (result && stbi_zlib_decode_noheader_buffer((char*)result, plain, (const char*)input,
                                                               packed) != (int)plain) {
                    free(result);
                    result = nullptr;
                }
                if (result) *size = (int)plain;
                free(input);
            }
            break;
        }
    } while (false);
    free(directory);
    fclose(f);
    return result;
}

// ---- imagens --------------------------------------------------------------

struct Image {
    int w = 0, h = 0;
    uint8_t* rgba = nullptr;
    ~Image() { free(rgba); }
};

bool decode(uint8_t* png, int size, Image& out) {
    if (!png) return false;
    int w, h, channels;
    // Pacotes em alta resolução não cabem na RAM do DS.
    if (stbi_info_from_memory(png, size, &w, &h, &channels) && w <= 512 && h <= 512)
        out.rgba = stbi_load_from_memory(png, size, &out.w, &out.h, &channels, 4);
    free(png);
    return out.rgba != nullptr;
}

// Imagem do pacote escolhido: de dentro do zip, ou da pasta (no subcaminho ou na raiz).
bool loadImage(const char* wanted, Image& out) {
    const char* root = s_packs.path[s_packs.selected];
    if (!root[0]) return false;
    int size = 0;
    uint8_t* data = nullptr;
    if (endsWith(root, ".zip")) {
        data = readZip(root, wanted, &size);
    } else {
        char path[300];
        snprintf(path, sizeof(path), "%s/%s", root, wanted);
        data = readFile(path, &size);
        const char* slash = strrchr(wanted, '/');
        if (!data && slash) {
            snprintf(path, sizeof(path), "%s/%s", root, slash + 1);
            data = readFile(path, &size);
        }
    }
    return decode(data, size, out);
}

// Pixel em RGBA5551, reamostrado como se a imagem tivesse (width, height).
uint16_t sample(const Image& img, int x, int y, int width, int height) {
    const uint8_t* p = img.rgba + ((y * img.h / height) * img.w + x * img.w / width) * 4;
    return (uint16_t)((p[0] >> 3) | ((p[1] >> 3) << 5) | ((p[2] >> 3) << 10) | (p[3] >= 128 ? 0x8000 : 0));
}

// ---- tiles cinza que recebem a cor do bioma (linha 10, colunas 12 a 15) ----

struct Tile { uint8_t p[256][4]; };

void getTile(const Image& img, int tx, int ty, Tile& t) {
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            memcpy(t.p[y * 16 + x],
                   img.rgba + (((ty * 16 + y) * img.h / 256) * img.w + (tx * 16 + x) * img.w / 256) * 4, 4);
}

void gray(Tile& t, int target) {
    bool already = true;
    float lum[256], sum = 0;
    int opaque = 0;
    for (int i = 0; i < 256; i++) {
        const int r = t.p[i][0], g = t.p[i][1], b = t.p[i][2];
        const int hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
        const int lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
        if (t.p[i][3] >= 128 && hi - lo > 8) already = false;
        lum[i] = 0.299f * r + 0.587f * g + 0.114f * b;
        if (t.p[i][3] >= 128) { sum += lum[i]; opaque++; }
    }
    if (already) return;
    const float mean = opaque ? sum / opaque : (float)target;
    const float k = target / (mean > 1 ? mean : 1);
    for (int i = 0; i < 256; i++) {
        int v = (int)(lum[i] * k);
        if (v > 255) v = 255;
        t.p[i][0] = t.p[i][1] = t.p[i][2] = (uint8_t)v;
    }
}

void putTile(uint16_t* atlas, int tx, int ty, const Tile& t) {
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            const uint8_t* p = t.p[y * 16 + x];
            atlas[(ty * 16 + y) * 256 + tx * 16 + x] = (uint16_t)(
                (p[0] >> 3) | ((p[1] >> 3) << 5) | ((p[2] >> 3) << 10) | (p[3] >= 128 ? 0x8000 : 0));
        }
}

void loadTerrain(const Image& img, uint16_t* atlas) {
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) atlas[y * 256 + x] = sample(img, x, y, 256, 256);

    static Tile t, overlay;                    // grandes demais para a pilha do DS
    getTile(img, 0, 0, t);   gray(t, 150); putTile(atlas, 12, 10, t);          // topo da grama
    getTile(img, 6, 2, overlay); gray(overlay, 150); putTile(atlas, 13, 10, overlay);  // franja
    getTile(img, 5, 3, t);   gray(t, 150); putTile(atlas, 14, 10, t);
    getTile(img, 2, 0, t);                                                     // terra sob a franja
    for (int i = 0; i < 256; i++) t.p[i][3] = overlay.p[i][3] >= 128 ? 0 : 255;
    putTile(atlas, 15, 10, t);
}

bool storeSkin(const Image& img, uint8_t* out) {
    const int height = img.h == img.w ? 64 : 32;        // skins novas (64x64): metade de cima
    uint16_t* skin = (uint16_t*)out;
    bool hatOpaque = true;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++) {
            skin[y * 64 + x] = sample(img, x, y, 64, height);
            if (x >= 32 && y < 16 && !(skin[y * 64 + x] & 0x8000)) hatOpaque = false;
        }
    if (hatOpaque)                                      // cobriria a cabeça: apaga
        for (int y = 0; y < 16; y++) memset(skin + y * 64 + 32, 0, 32 * 2);
    return true;
}

} // namespace

const char* packStatus() { return s_status; }

void packLoadSky(uint8_t* sky) {
    if (!s_card) return;
    static const char* const BODIES[2] = {"terrain/sun.png", "terrain/moon.png"};
    for (int i = 0; i < 2; i++) {
        Image img;
        if (!loadImage(BODIES[i], img)) continue;
        uint16_t* out = (uint16_t*)(sky + i * 32 * 32 * 2);
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++) {
                *out++ = sample(img, x, y, 32, 32);      // o fundo escuro some em sky.cpp
            }
    }
    Image img;
    if (loadImage("environment/clouds.png", img)) {
        uint8_t* out = sky + 32 * 32 * 2 * 2;
        for (int y = 0; y < 128; y++)
            for (int x = 0; x < 128; x += 8) {
                int bits = 0;
                for (int i = 0; i < 8; i++)
                    if (sample(img, x + i, y, 256, 256) & 0x8000) bits |= 1 << i;
                *out++ = (uint8_t)bits;
            }
    }
}

void packLoadTerrain(uint16_t* atlas) {
    if (!s_card) return;
    Image img;
    if (loadImage("terrain.png", img)) loadTerrain(img, atlas);
}

void packScan() {
    strcpy(s_packs.name[0], "Default");
    strcpy(s_skins.name[0], "Default");
    s_packs.path[0][0] = s_skins.path[0][0] = 0;
    s_packs.count = s_skins.count = 1;
    s_card = fatInitDefault();
    if (!s_card) {
        snprintf(s_status, sizeof(s_status), "Pack: built-in (no SD)");
        return;
    }
    if (FILE* f = fopen(PACK_ROOT "/pack.zip", "rb")) {
        fclose(f);
        add(s_packs, PACK_ROOT "/pack.zip", "pack");
    }
    scan(s_packs, PACK_ROOT "/packs", ".zip", true);
    scan(s_skins, PACK_ROOT "/skins", ".png", false);

    if (FILE* f = fopen(PACK_ROOT "/options.txt", "r")) {
        char line[128];
        List* const lists[] = {&s_packs, &s_skins};
        for (List* list : lists) {
            if (!fgets(line, sizeof(line), f)) break;
            line[strcspn(line, "\r\n")] = 0;
            select(*list, line);
        }
        if (fgets(line, sizeof(line), f)) g_fastGraphics = line[0] == '1';
        fclose(f);
    }
}

const char* packName() { return s_packs.name[s_packs.selected]; }
const char* skinName() { return s_skins.name[s_skins.selected]; }
void packNext() { s_packs.selected = (s_packs.selected + 1) % s_packs.count; }
void skinNext() { s_skins.selected = (s_skins.selected + 1) % s_skins.count; }

void graphicsToggle() { g_fastGraphics = !g_fastGraphics; }

void packSave() {
    if (!s_card) return;
    mkdir(PACK_ROOT, 0777);
    if (FILE* f = fopen(PACK_ROOT "/options.txt", "w")) {
        fprintf(f, "%s\n%s\n%d\n", s_packs.path[s_packs.selected], s_skins.path[s_skins.selected],
                g_fastGraphics ? 1 : 0);
        fclose(f);
    }
}

void packLoad(uint16_t* atlas, uint8_t* hud, uint8_t* skin, uint8_t* mobs, uint16_t* items) {
    if (!s_card) return;
    bool terrain = false, gui = false, font = false;
    {
        Image img;
        if (loadImage("terrain.png", img)) { loadTerrain(img, atlas); terrain = true; }
    }
    {
        Image img;
        if (loadImage("gui/gui.png", img)) {
            uint16_t* out = (uint16_t*)hud;
            for (int y = 0; y < 22; y++)
                for (int x = 0; x < 182; x++) *out++ = sample(img, x, y, 256, 256);
            for (int y = 22; y < 46; y++)
                for (int x = 0; x < 24; x++) *out++ = sample(img, x, y, 256, 256);
            gui = true;
        }
    }
    {
        Image img;
        if (loadImage("font/default.png", img)) {
            uint8_t* out = hud + (182 * 22 + 24 * 24) * 2;
            for (int y = 0; y < 128; y++)
                for (int x = 0; x < 128; x += 8) {
                    int bits = 0;
                    for (int i = 0; i < 8; i++)
                        if (sample(img, x + i, y, 128, 128) & 0x8000) bits |= 1 << i;
                    *out++ = (uint8_t)bits;
                }
            font = true;
        }
    }

    static const char* const MOB_FILES[6] = {"mob/pig.png", "mob/cow.png", "mob/sheep.png",
                                             "mob/sheep_fur.png", "mob/chicken.png",
                                             "mob/zombie.png"};
    for (int i = 0; i < 6; i++) {
        Image img;
        if (!loadImage(MOB_FILES[i], img)) continue;
        uint16_t* out = (uint16_t*)(mobs + i * PACK_SKIN_BYTES);
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 64; x++) *out++ = sample(img, x, y, 64, img.h == img.w ? 64 : 32);
        uint16_t* skin = (uint16_t*)(mobs + i * PACK_SKIN_BYTES);
        bool hatOpaque = i == 5;                  // zumbi: chapéu opaco cobriria o rosto
        for (int y = 0; y < 16 && hatOpaque; y++)
            for (int x = 32; x < 64; x++) if (!(skin[y * 64 + x] & 0x8000)) { hatOpaque = false; break; }
        if (hatOpaque)
            for (int y = 0; y < 16; y++) memset(skin + y * 64 + 32, 0, 32 * 2);
    }
    {
        Image img;
        if (items && loadImage("gui/items.png", img))
            for (int y = 0; y < 256; y++)
                for (int x = 0; x < 256; x++) items[y * 256 + x] = sample(img, x, y, 256, 256);
    }
    // Skin: a escolhida; em "Default", a do pacote, se houver.
    {
        Image img;
        const char* path = s_skins.path[s_skins.selected];
        int size = 0;
        uint8_t* data = path[0] ? readFile(path, &size) : nullptr;
        if (data ? decode(data, size, img) : loadImage("mob/char.png", img)) storeSkin(img, skin);
    }
    snprintf(s_status, sizeof(s_status), "Pack:%s%s%s%s", terrain ? " tex" : "", gui ? " gui" : "",
             font ? " font" : "", terrain || gui || font ? "" : " built-in");
}
