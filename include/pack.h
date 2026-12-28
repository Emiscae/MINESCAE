#pragma once
#include <stdint.h>

// Pacotes de textura e skins do cartão SD, por cima dos embutidos.
//   /minescae/packs/  pacotes: .zip ou pastas com os PNGs (/minescae/pack.zip também vale)
//   /minescae/skins/  skins .png
// A escolha fica salva em /minescae/options.txt.

#define PACK_HUD_BYTES ((182 * 22 + 24 * 24) * 2 + 128 * 128 / 8)   // formato de data/hud.bin
#define PACK_SKIN_BYTES (64 * 32 * 2)

void packScan();                    // lista o cartão e recupera a escolha salva
const char* packName();             // pacote escolhido ("Default" = embutido)
const char* skinName();             // skin escolhida ("Default" = a do pacote)
void packNext();
void skinNext();
void packSave();

// atlas (256x256), hud e skin já vêm com o conteúdo embutido; só o achado é trocado.
void packLoad(uint16_t* atlas, uint8_t* hud, uint8_t* skin);

const char* packStatus();   // resumo para a tela de debug
