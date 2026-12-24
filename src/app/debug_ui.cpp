#include "game/player/player_input.hpp"
#include "app/ui/prompts.hpp"
#include "app/app.hpp"
#include "app/game_improvements.hpp"
#include "app/music_choice.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

#include "engine/lang.hpp"
#include "game/game_state.hpp"
#include "game/story_flags.hpp"
#include "game/player/precise_pose.hpp"
#include "render/render_logic.hpp"
namespace od::app {

void App::drawDebugMenu() {
    ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(330, 470), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("OpenDash  (F1)", &showMenu) && ImGui::BeginTabBar("f1tabs")) {
        if (ImGui::BeginTabItem("Cenarios")) {
            ImGui::Text("Atual: ST%02X  sub %d", stage, sub);
            ImGui::Text("banco: %zu modelos", current.bankIndex.size());
            if (!current.sky.empty()) ImGui::Text("ceu: %zu camadas", current.sky.size());
            if (!loadError.empty()) ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "%s", loadError.c_str());
            ImGui::TextDisabled("PgUp/PgDn estagio   [ ] sub-sala");
            ImGui::Separator();
            ImGui::BeginChild("stages", ImVec2(120, 0), ImGuiChildFlags_Borders);
            for (const auto& si : stages) {
                char label[32];
                std::snprintf(label, sizeof label, "ST%02X  (%d)", si.stage, si.subs);
                if (ImGui::Selectable(label, si.stage == browseStage)) browseStage = si.stage;
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) reload(si.stage, 0);
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("subs", ImVec2(0, 0));
            ImGui::Text("ST%02X", browseStage);
            for (int i = 0; i < subCount(browseStage); ++i) {
                char label[32];
                std::snprintf(label, sizeof label, "sub-sala %d", i);
                const bool active = browseStage == stage && i == sub;
                if (ImGui::Selectable(label, active)) reload(browseStage, i);
            }
            ImGui::Separator();
            ImGui::TextDisabled("cam %.0f %.0f %.0f", cam.eye[0], cam.eye[1], cam.eye[2]);
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Jogo")) {
            if (ImGui::Button("Setup...")) { // the setup screen (app/setup_screen): OpenDash again with --setup
                const char* base = SDL_GetBasePath();
#ifdef _WIN32
                const std::string exe = std::string(base ? base : "") + "opendash.exe";
#else
                const std::string exe = std::string(base ? base : "") + "opendash";
#endif
                const char* args[] = {exe.c_str(), "--setup", nullptr};
                if (SDL_Process* p = SDL_CreateProcess(args, false)) {
                    SDL_DestroyProcess(p); // (only SDL's handle: the new OpenDash runs on)
                    running = false;
                } else {
                    SDL_Log("setup: %s did not start (%s)", exe.c_str(), SDL_GetError());
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Fecha o jogo e abre a tela de setup: os dados do jogo (PC ou disco) e o opendash.ini.");
            if (playerView.ok) { // new game / load / save (game/game_init, game/save_image)
                ImGui::SeparatorText("Jogo");
                // dev cheat: the owned flags (0xa73cc0) the menus list. Equipment lists FUN_005ec180(kind):
                // flag = [0x91b3c4 + kind * 2] + 0x380 + i, i from 1 (special weapons 3) below [0x91b3b8 + kind
                // * 2]: special weapons 0x383..0x391, buster parts 0x395..0x3b3, helmets 0x3b9..0x3ba, armours
                // 0x3bd..0x3c3, shoes 0x3c9..0x3cd; items 0x400..0x451 (kind 0 of the items page), the third
                // buster slot 0x3d9, and the zenny 0xa6d1a8 at its maximum (Maybe_AddZenny 0x5e51a0). Other key
                // items (0x3d0..0x3ff) stay off: the story reads them.
                if (ImGui::Button("cheat: todas as armas e itens")) {
                    auto own = [&](uint32_t from, uint32_t to) {
                        for (uint32_t n = from; n <= to; ++n)
                            od::port::setStoryFlag(n);
                    };
                    own(0x383, 0x391); // special weapons
                    own(0x395, 0x3b3); // buster parts
                    own(0x3b9, 0x3ba); // helmets
                    own(0x3bd, 0x3c3); // armours
                    own(0x3c9, 0x3cd); // shoes (jet skates ...)
                    own(0x400, 0x451); // items
                    own(0x3d9, 0x3d9); // third buster slot
                    od::port::gameState().zenny = 9999999;
                    SDL_Log("cheat: special weapons, buster parts, helmets, armours, shoes, items, slot 3, zenny");
                }
                if (ImGui::TreeNode("Melhorias")) { // OpenDash's changes to the game (app/game_improvements)
                    const auto item = [&](const char* label, const char* key, bool& on, const char* tip) {
                        if (ImGui::Checkbox(label, &on)) {
                            applyImprovements(cfg);
                            od::saveConfigValue(key, on ? "1" : "0");
                        }
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
                    };
                    item("melhorias ligadas", "improvements", cfg.improvements,
                         "Desmarcado: o jogo se comporta como o original, sem nenhuma das melhorias abaixo\n"
                         "(no multiplayer vale o do host).");
                    ImGui::BeginDisabled(!cfg.improvements);
                    item("atirar andando", "moving_fire", cfg.movingFire,
                         "Com o botao de tiro segurado, andar, virar ou parar nao interrompe os tiros.");
                    ImGui::BeginDisabled(!cfg.movingFire); // without it the original's cancel is always there
                    item("cancelar a animacao do tiro", "shot_cancel", cfg.shotCancel,
                         "Um toque para a frente corta o fim da animacao do tiro e o proximo sai antes, como no\n"
                         "original.");
                    ImGui::EndDisabled();
                    item("mira travada firme", "steady_lock_on", cfg.steadyLockOn,
                         "A mira nao trava atraves de paredes e nao se solta quando o Mega Man apanha.");
                    item("saida rapida das areas", "quick_exits", cfg.quickExits,
                         "O fim da saida escurece e a area seguinte carrega rapido, sem a cortina do PS1.");
                    item("saida rapida nas portas", "quick_door_exits", cfg.quickDoorExits,
                         "Desmarcado: as portas abrem e a cortina de saida do PS1 toca inteira.\n"
                         "Marcado: o fim da saida escurece e a sala seguinte carrega rapido, como nas\n"
                         "outras saidas.");
                    item("dungeons escuras", "dark_dungeons", cfg.darkDungeons,
                         "As salas das dungeons escurecem com a distancia, como no PS1.");
                    ImGui::EndDisabled();
                    ImGui::TreePop();
                }
                // the title menu offers difficulties 1..1 + min(0xa6d19c, 3) only when that record is set
                // (0x4292cb / 0x4295b0); else a new game is difficulty 1 (0x4292e5)
                uint16_t records = 0;
                for (const SaveEntry& e : saveList)
                    if (e.valid) records = std::max(records, e.records);
                static int newDifficulty = 1;
                if (records != 0) {
                    const int top = 1 + std::min<int>(records, 3);
                    ImGui::SetNextItemWidth(120);
                    ImGui::SliderInt("dificuldade", &newDifficulty, 1, top);
                    newDifficulty = std::clamp(newDifficulty, 1, top);
                } else {
                    newDifficulty = 1;
                }
                if (ImGui::Button("Novo jogo")) {
                    leaveTitle();
                    playerView.startGame(nullptr, uint8_t(newDifficulty));
                }
                if (records == 0) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("dificuldade 1 (o jogo so oferece escolha apos zerar)");
                }
                if (ImGui::TreeNode("Carregar save")) {
                    for (const SaveEntry& e : saveList) {
                        ImGui::BeginDisabled(!e.valid);
                        if (ImGui::Selectable(e.label.c_str())) {
                            leaveTitle();
                            loadSave(e.path);
                        }
                        ImGui::EndDisabled();
                    }
                    if (saveList.empty()) ImGui::TextDisabled("nenhum save encontrado");
                    if (ImGui::SmallButton("atualizar lista")) refreshSaves();
                    ImGui::TreePop();
                }
                ImGui::SetNextItemWidth(220);
                if (ImGui::BeginCombo("historia do jogo livre", storySaveLabel.c_str())) {
                    if (ImGui::Selectable("nenhum (historia 0)", storySavePath.empty())) setStorySave("nenhum");
                    for (const SaveEntry& e : saveList) {
                        if (!e.valid) continue;
                        if (ImGui::Selectable(e.label.c_str(), e.path == storySavePath)) setStorySave(e.path.string());
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("F2 / jogar numa sala do navegador usa a historia e as flags deste save "
                                      "(so leitura; opendash.ini story_save=). Vale na proxima entrada em F2.");
                static int saveSlot = 0;
                ImGui::BeginDisabled(!playerView.play);
                ImGui::SetNextItemWidth(80);
                ImGui::Combo("##slot", &saveSlot, "slot 0\0slot 1\0slot 2\0");
                ImGui::SameLine();
                if (ImGui::Button("Salvar")) {
                    char nm[24];
                    std::snprintf(nm, sizeof nm, "DASH2-%02d.DAT", saveSlot);
                    playerView.saveGame(savesDir / nm, uint8_t(saveSlot)); // never the game's directory
                    refreshSaves();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::TextDisabled("-> saves/ do OpenDash");
                if (!playerView.saveMessage.empty()) ImGui::TextWrapped("%s", playerView.saveMessage.c_str());
            }
            if (playerView.ok && !playerView.frames.empty()) {
                ImGui::SeparatorText("Megaman");
                ImGui::SliderInt("animacao", &playerView.anim, 0, int(playerView.frames.size()) - 1);
                playerView.anim = std::clamp(playerView.anim, 0, int(playerView.frames.size()) - 1);
                const int nf = std::max(playerView.frames[size_t(playerView.anim)], 1);
                playerView.frame %= nf;
                ImGui::SliderInt("frame", &playerView.frame, 0, nf - 1);
                ImGui::Checkbox("tocar", &playerView.playing);
                if (bool on = playerView.play; ImGui::Checkbox("jogar (F2)", &on)) { // as the F2 key
                    if (!on) {
                        playerView.leavePlay();
                    } else {
                        leaveTitle();
                        playerView.enterPlay(current);
                    }
                }
                ImGui::Checkbox("controles classicos (camera do jogo, tanque)", &classicControls);
                if (!classicControls && ImGui::TreeNode("jet skates (camera)")) {
                    auto& st = playerView.skateTune;
                    ImGui::SliderFloat("atraso da camera (s)", &st.chaseSmooth, 0.05f, 1.0f);
                    ImGui::SliderFloat("espera apos mouse (s)", &st.manualHold, 0.0f, 3.0f);
                    ImGui::SliderFloat("inclinacao (graus, - = contra)", &st.rollDeg, -15.0f, 15.0f);
                    ImGui::SliderFloat("FOV extra (graus)", &st.fovDeg, 0.0f, 20.0f);
                    ImGui::TreePop();
                }
                ImGui::TextDisabled("teclado: WASD/setas mover, E (ou K) usar/falar, espaco pular,");
                ImGui::TextDisabled("J atirar/chutar, I triangulo, Q L1, R R1, Z L2 olhar, C R2,");
                ImGui::TextDisabled("Enter start, Backspace select. Mouse: mover = camera,");
                ImGui::TextDisabled("botao esquerdo = atirar/chutar, botao direito = mirar/travar (R2).");
                ImGui::TextDisabled("Esc / F1 soltam o mouse.");
                playerView.modern = !classicControls;
                if (!playerView.playError.empty())
                    ImGui::TextColored(ImVec4(1, 0.6f, 0.3f, 1), "%s", playerView.playError.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("%d frames", nf);
            }
            if (!playerView.ok) ImGui::TextDisabled("jogo indisponivel");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Video")) {
            {
                const od::AaBackend active = renderer->activeBackend();
                if (ImGui::BeginCombo("anti-aliasing", od::aaBackendName(active))) {
                    // probed when the combo is first opened (the probe initialises every backend: NGX ...)
                    static std::vector<od::AaBackend> avail = renderer->availableBackends();
                    for (od::AaBackend b : avail)
                        if (ImGui::Selectable(od::aaBackendName(b), b == active)) {
                            aaBackend = b;
                            renderer->setAntiAliasing(aaBackend, aaQuality);
                        }
                    ImGui::EndCombo();
                }
                static const char* kQualities[] = {"native", "quality", "balanced", "performance"};
                int q = int(aaQuality);
                if (ImGui::Combo("qualidade AA", &q, kQualities, 4)) {
                    aaQuality = od::AaQuality(q);
                    renderer->setAntiAliasing(aaBackend, aaQuality);
                }
            }
            if (ImGui::Checkbox("vsync", &vsync)) {
                renderer->setVsync(vsync);
                od::saveConfigValue("vsync", vsync ? "1" : "0");
            }
            {
                static const char* kViews[] = {"final", "cor", "movimento", "normais", "profundidade", "reativo"};
                if (ImGui::Combo("debug view", &debugView, kViews, 6))
                    renderer->setDebugView(od::DebugView(debugView));
            }
            { // the sun: where it is, and seen in the sky (no ray tracing needed)
                ImGui::SeparatorText("Sol");
                bool changed = ImGui::SliderFloat("direcao", &sunAzimuth, 0.0f, 360.0f, "%.0f graus");
                changed |= ImGui::SliderFloat("altura", &sunElevation, 5.0f, 90.0f, "%.0f graus");
                changed |= ImGui::Checkbox("sol no ceu", &sunDiscOn);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("O disco do sol, com o brilho em volta, na direcao de onde vem a luz.\n"
                                      "So nas salas que tem ceu.");
                changed |= ImGui::SliderFloat("tamanho do sol", &sunDiscSize, 0.3f, 6.0f, "%.1f graus");
                if (changed) applySun();
            }
            if (renderer->rayTracingSupported()) {
                ImGui::SeparatorText("Ray tracing");
                if (ImGui::Checkbox("usar ray tracing", &rayTracing)) {
                    renderer->setRayTracing(rayTracing);
                    od::saveConfigValue("ray_tracing", rayTracing ? "1" : "0");
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Desligado: as sombras do sol vem de um mapa de sombras (mais leve), sem oclusao\n"
                                      "ambiente, e a luz de tiros e explosoes atravessa paredes.");
            }
            if (renderer->sunShadowsSupported()) { // experiment: the sun's shadows (ray-traced, else a shadow map)
                const bool rt = renderer->rayTracingEnabled();
                ImGui::SeparatorText(rt ? "Sombras do sol (ray tracing)" : "Sombras do sol (shadow map)");
                bool changed = ImGui::Checkbox("sombras do sol", &sunOn);
                if (!rt) {
                    static const int kSizes[] = {1024, 2048, 4096};
                    static const char* kSizeNames[] = {"1024 (leve)", "2048", "4096 (nitida)"};
                    int s = sunMapSize <= 1024 ? 0 : sunMapSize <= 2048 ? 1 : 2;
                    if (ImGui::Combo("resolucao da sombra", &s, kSizeNames, 3)) {
                        sunMapSize = kSizes[s];
                        changed = true;
                    }
                    changed |= ImGui::SliderFloat("alcance da sombra", &sunMapReach, 1500.0f, 12000.0f, "%.0f");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Ate que distancia em volta do que a camera ve o mapa de sombras cobre.\n"
                                          "Maior = sombras mais longe, porem menos nitidas.");
                }
                changed |= ImGui::SliderFloat("forca (aberto)", &sunStrength, 0.0f, 1.0f, "%.2f");
                changed |= ImGui::SliderFloat("forca (sala fechada)", &sunStrengthClosed, 0.0f, 1.0f, "%.2f");
                changed |= ImGui::SliderFloat("penumbra (experimento; 0 = sombra dura)", &sunSoftness, 0.0f, 5.0f, "%.1f graus");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("O tamanho do sol no ceu: a sombra fica nitida perto do que a projeta\n"
                                      "e mais suave quanto mais longe.");
                changed |= ImGui::SliderFloat("cor na sombra (experimento)", &sunTint, 0.0f, 1.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("A sombra puxa para o azul do ceu e a area iluminada para o tom quente do sol.\n"
                                      "So em salas a ceu aberto.");
                if (changed) applySun();
                if (rt) {
                    ImGui::SeparatorText("Oclusao ambiente (experimento, ray tracing)");
                    ImGui::Checkbox("escurecer cantos e contatos", &occlusionOn);
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Cantos, quinas e o chao sob os personagens perdem a luz do ambiente.\n"
                                          "Funciona com o sol ligado ou desligado, e em salas fechadas.");
                    if (occlusionOn) {
                        ImGui::SliderFloat("forca da oclusao", &occlusionStrength, 0.0f, 1.0f, "%.2f");
                        ImGui::SliderFloat("alcance da oclusao", &occlusionRadius, 20.0f, 400.0f, "%.0f");
                    }
                } else
                    ImGui::TextDisabled(renderer->rayTracingSupported() ? "Oclusao ambiente: so com ray tracing ligado"
                                                                       : "Oclusao ambiente: GPU sem ray tracing");
            }
            else
                ImGui::TextDisabled("Sol e oclusao ambiente: GPU sem ray tracing");
            ImGui::SeparatorText("Estilo anime (experimento)");
            ImGui::Checkbox("luz em faixas nos personagens", &toonOn);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("A luz do sol cai nos personagens em duas faixas chapadas (claro / sombra), sem degrade.\n"
                                  "Segue o sol acima: so aparece com 'sombras do sol' ligado. A ceu aberto a faixa\n"
                                  "escura e a sombra do cenario (forca e cor do sol); em sala fechada a luz vem da\n"
                                  "direcao do sol sem projetar sombra, e a faixa escura e a luz da sala escurecida\n"
                                  "pela 'sombra a mais'.");
            if (toonOn) {
                ImGui::SliderFloat("sombra a mais nos personagens", &toonShade, 0.0f, 1.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("0 = a faixa escura dos personagens e igual a sombra do cenario.\n"
                                      "Em sala fechada e na sombra de paredes e objetos e a forca inteira da faixa escura.");
                ImGui::SliderFloat("faixa de brilho (0 = desligada)", &toonHighlight, 0.0f, 1.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Terceira faixa: a parte do personagem mais virada para o sol fica mais clara.\n"
                                      "Fica presa ao modelo: nao muda quando a camera gira.");
                ImGui::SliderFloat("luz de contorno (0 = desligada)", &toonRim, 0.0f, 1.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("A borda dos personagens acende pelas luzes que existem: o sol no lado iluminado,\n"
                                      "o ceu no que olha para cima, e tiros e explosoes (com a luz das particulas ligada).");
            }
            ImGui::Checkbox("traco em volta dos personagens", &outlineOn);
            if (outlineOn) {
                ImGui::SliderFloat("espessura do traco", &outlineWidth, 0.5f, 5.0f, "%.1f");
                ImGui::SliderFloat("cor do personagem no traco", &outlineOwnColour, 0.0f, 1.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("0 = traco escuro neutro; acima disso o traco puxa a cor do que ele contorna.");
                ImGui::Checkbox("traco no cenario tambem", &outlineScenery);
            }
            ImGui::SeparatorText("Bloom (experimento)");
            ImGui::Checkbox("brilho em volta de tiros e explosoes", &bloomOn);
            if (bloomOn) ImGui::SliderFloat("forca do bloom", &bloomStrength, 0.0f, 3.0f, "%.2f");
            ImGui::SeparatorText("Modelos subdivididos (experimento)");
            ImGui::SliderInt("subdivisao (1 = original)", &modelSubdivisionLevel, 1, 4);
            if (modelSubdivisionLevel > 1) ImGui::SliderFloat("arredondar", &modelSubdivisionAmount, 0.0f, 1.0f, "%.2f");
            ImGui::SeparatorText("Luz das particulas");
            if (ImGui::Checkbox("tiros e explosoes iluminam o cenario", &particleLights))
                od::saveConfigValue("particle_lights", particleLights ? "1" : "0");
            if (particleLights) {
                ImGui::SliderFloat("forca da luz", &particleLightStrength, 0.0f, 4.0f, "%.2f");
                ImGui::SliderFloat("alcance", &particleLightRadius, 100.0f, 1500.0f, "%.0f");
            }
            if (!current.sky.empty()) ImGui::Checkbox("ceu 3D (desmarcado = 2D original)", &skyDome);
            if (ImGui::Checkbox("dissolver o cenario na frente do foco", &dissolve))
                od::saveConfigValue("dissolve", dissolve ? "1" : "0");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("O cenario entre a camera e o Megaman (e o alvo da mira) se desfaz em volta deles,\n"
                                  "como no Baldur's Gate 3.");
            if (dissolve) {
                ImGui::SameLine();
                ImGui::Checkbox("ver pecas", &seeThroughDebug);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Cada peca do cenario com uma cor; as que estao abertas (escondendo o foco) em vermelho.");
            }
            if (ImGui::Checkbox("Megaman fora das paredes", &clearance))
                od::saveConfigValue("clearance", clearance ? "1" : "0");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("So o desenho: o modelo do Megaman e empurrado para fora das paredes em que afundaria.\n"
                                  "A posicao e a colisao do jogo nao mudam.");
            {
                bool precisePoses = od::precise::enabled();
                if (ImGui::Checkbox("animacoes suaves (desmarcado = tremido original do PS1)", &precisePoses))
                    od::precise::setEnabled(precisePoses);
            }
            ImGui::Checkbox("texto HD (desmarcado = fonte original do PS1)", &messageUi.hdText);
            {
                static const char* kSizes[] = {"grande (original)", "medio (padrao)", "pequeno"};
                int ts = std::clamp(playerView.textSize, 0, 2);
                if (ImGui::Combo("tamanho do texto", &ts, kSizes, 3)) {
                    playerView.textSize = ts;
                    static const char* const kNames[3] = {"grande", "medio", "pequeno"};
                    od::saveConfigValue("text_size", kNames[ts]);
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Janelas de dialogo e textos dos menus (as legendas das cenas ficam como estao).");
            }
            {
                static const char* kStyles[] = {"PlayStation (padrao)", "Xbox / PC", "Steam Deck", "Nintendo Switch"};
                int bs = buttonStyle();
                if (ImGui::Combo("estilo dos botoes", &bs, kStyles, 4)) {
                    setButtonStyle(bs);
                    static const char* const kNames[4] = {"playstation", "xbox", "steamdeck", "switch"};
                    od::saveConfigValue("button_style", kNames[bs]);
                }
            }
            ImGui::Checkbox("paineis HD (desmarcado = pixel art original)", &hdArtArg);
            {
                bool snappy = od::port::menuSnappy();
                if (ImGui::Checkbox("menu responsivo (desmarcado = cursor original do PS1)", &snappy))
                    od::port::setMenuSnappy(snappy);
                bool unified = od::port::menuUnified();
                if (ImGui::Checkbox("menus unificados (experimento)", &unified)) od::port::setMenuUnified(unified);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Todos os menus respondem igual: repeticao ao segurar (~270 ms, depois ~10/s),\n"
                                      "movimento durante as animacoes do cursor e toques rapidos nao se perdem.");
            }
            {
                ImGui::SeparatorText("Neblina");
                static const char* kFogModes[] = {"desligada", "original (PS1)", "remaster"};
                int fm = int(fogMode);
                bool changed = ImGui::Combo("neblina", &fm, kFogModes, 3);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("original: a do PS1, opaca no fim da distancia de desenho dele.\n"
                                      "remaster: neblina suave por distancia e altura; pesada so com a nevasca "
                                      "de Yosionke.");
                ImGui::BeginDisabled(fm != int(od::FogMode::Remaster));
                changed |= ImGui::SliderFloat("distancia", &fogDistance, 0.25f, 4.0f, "%.2fx");
                ImGui::EndDisabled();
                static const char* kFogSources[] = {"so a do PS1", "OpenDash (todos os estagios)"};
                int fs = int(fogSource);
                const bool sourceChanged = ImGui::Combo("neblina pelo disco", &fs, kFogSources, 2);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Rodando do disco do PS1: o jogo original so escurece as dungeons com a distancia\n"
                                      "(so no modo original). OpenDash da a sua neblina a todos os estagios, como no remaster do PC.");
                if (sourceChanged) {
                    fogSource = FogSource(fs);
                    od::saveConfigValue("fog_source", fogSource == FogSource::Ps1 ? "ps1" : "opendash");
                }
                if (changed || sourceChanged) {
                    fogMode = od::FogMode(fm);
                    renderer->setFog(fogFor(current, fogMode, fogDistance, fogSource));
                }
                if (ImGui::IsItemDeactivatedAfterEdit() || (changed && !ImGui::IsItemActive())) {
                    od::saveConfigValue("fog", fogMode == od::FogMode::Off       ? "off"
                                               : fogMode == od::FogMode::Classic ? "classic"
                                                                                 : "remaster");
                    char d[16];
                    std::snprintf(d, sizeof d, "%.2f", fogDistance);
                    od::saveConfigValue("fog_distance", d);
                }
                if (current.fogEnd <= current.fogStart) ImGui::TextDisabled("esta sala nao tem neblina");
            }
            {
                ImGui::SeparatorText("Agua");
                static const char* kWaterModes[] = {"original (PS1)", "remaster"};
                int wm = waterRemaster ? 1 : 0;
                if (ImGui::Combo("embaixo d'agua", &wm, kWaterModes, 2)) {
                    waterRemaster = wm == 1;
                    od::saveConfigValue("water", waterRemaster ? "remaster" : "classic");
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("original: a ondulacao de linhas da tela do PS1 / PSP.\n"
                                      "remaster: ondulacao suave, cor mais funda embaixo, causticas e raios de luz.");
            }
            {
                ImGui::SeparatorText("Neve");
                static const char* kWeatherModes[] = {"original (PS1)", "remaster"};
                int wm = weatherRemaster ? 1 : 0;
                if (ImGui::Combo("neve e nevasca", &wm, kWeatherModes, 2)) {
                    weatherRemaster = wm == 1;
                    od::saveConfigValue("weather", weatherRemaster ? "remaster" : "classic");
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("original: os sprites de neve e a camada de nevasca na tela, como o jogo desenha.\n"
                                      "remaster: flocos no mundo, que caem com o vento e pousam no chao e nos telhados\n"
                                      "(nada debaixo de um teto); na nevasca, rajadas de neve soprada pelo cenario.");
                if (weatherRemaster && ImGui::TreeNode("ajustes da neve remaster")) {
                    // the set of the weather on screen (the last conditions the frame read)
                    const bool blizzard = weatherLog.blizzards > 0;
                    PrecipTuning& t = blizzard ? blizzardTuning : snowTuning;
                    ImGui::TextDisabled(blizzard ? "ajustando: nevasca" : "ajustando: neve das cidades");
                    struct Knob {
                        const char* name;
                        float* value;
                        float lo, hi;
                        const char* tip;
                    };
                    const Knob knobs[] = {
                        {"queda", &t.fall, 0.1f, 4.0f, "velocidade com que os flocos descem"},
                        {"deriva", &t.drift, 0.0f, 4.0f, "quanto o vento da neve leva os flocos de lado"},
                        {"vento da nevasca", &t.blow, 0.0f, 3.0f, "velocidade do vento nas nevascas (ST10 / ST11)"},
                        {"densidade", &t.density, 0.1f, 2.0f, "quantos flocos caem (ate 2)"},
                        {"tamanho", &t.size, 0.25f, 4.0f, "tamanho de cada floco no mundo (1 = o sprite do PS1 na distancia do Mega Man)"},
                        {"brilho", &t.brightness, 0.25f, 2.0f, "brilho dos flocos (1 = o cinza do PS1)"},
                        {"redemoinho", &t.swirl, 0.0f, 4.0f, "redemoinhos lentos do vento"},
                        {"balanco", &t.flutter, 0.0f, 4.0f, "o vaivem de cada floco"},
                        {"caos", &t.chaos, 0.0f, 4.0f,
                         "a desordem do movimento: cada floco se desvia do vento comum e treme (0 = todos juntos)"},
                        {"alcance", &t.reach, 0.1f, 3.0f, "ate que distancia ha flocos (1 = 4000 unidades, 3 = o maximo)"},
                        {"rastro", &t.streak, 0.0f, 4.0f, "rastro dos flocos na nevasca"},
                    };
                    for (const Knob& k : knobs) {
                        ImGui::SliderFloat(k.name, k.value, k.lo, k.hi, "%.2f");
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", k.tip);
                    }
                    if (ImGui::Button("padrao")) t = blizzard ? kBlizzardTuning : kSnowTuning;
                    ImGui::SameLine();
                    if (ImGui::Button("copiar valores")) {
                        std::string s = blizzard ? "nevasca:" : "neve:";
                        char v[48];
                        for (const Knob& k : knobs) {
                            std::snprintf(v, sizeof v, " %s=%.2f", k.name, *k.value);
                            s += v;
                        }
                        ImGui::SetClipboardText(s.c_str());
                    }
                    ImGui::TreePop();
                }
            }
            ImGui::EndTabItem();
        }
        if (playerView.ok && ImGui::BeginTabItem("Som e idioma")) {
            if (playerView.mixer) {
                ImGui::SeparatorText("Som");
                ImGui::Checkbox("mudo", &playerView.audioMute);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(160);
                ImGui::SliderFloat("volume", &playerView.audioVolume, 0.0f, 1.0f, "%.2f");
                ImGui::SameLine();
                ImGui::Checkbox("log", &playerView.audioLog);
                if (!playerView.mixer->hasDevice()) ImGui::TextDisabled("sem dispositivo de audio (silencioso)");
                ImGui::SetNextItemWidth(160);
                if (ImGui::SliderFloat("haptico DualSense (experimento; 0 = desligado)", &playerView.hapticGain, 0.0f, 2.0f, "%.2f")) {
                    playerView.mixer->setHapticGain(playerView.hapticGain);
                    if (playerView.hapticGain > 0.0f && !playerView.mixer->hasHaptics() && playerView.mixer->hasDevice())
                        playerView.mixer->openHaptics(); // turned on: the controller's device found now
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) // saved once the drag ends
                    od::saveConfigValue("haptics", std::to_string(playerView.hapticGain));
                ImGui::SameLine();
                ImGui::TextDisabled(playerView.mixer->hasHaptics() ? "(controle no cabo)" : "(sem DualSense no cabo)");
                if (od::music_choice::ps1Available()) { // app/music_choice: takes effect at the next music load
                    bool ps1 = od::music_choice::ps1();
                    if (ImGui::Checkbox("músicas do PS1 (do disco)", &ps1)) {
                        od::music_choice::setPs1(ps1);
                        od::saveConfigValue("ps1_music", ps1 ? "1" : "0");
                    }
                    ImGui::SameLine();
                    ImGui::TextDisabled("(vale ao entrar na próxima área)");
                }
                if (od::music_choice::available() && !od::music_choice::ps1()) {
                    bool ext = od::music_choice::extended();
                    if (ImGui::Checkbox("músicas estendidas", &ext)) {
                        od::music_choice::setExtended(ext);
                        od::saveConfigValue("extended_music", ext ? "1" : "0");
                    }
                    ImGui::SameLine();
                    ImGui::TextDisabled("(vale ao entrar na próxima área)");
                }
                if (ImGui::Checkbox("legendas das falas sem janela", &subtitles.enabled))
                    od::saveConfigValue("subtitles", subtitles.enabled ? "1" : "0");
            }
            {
                ImGui::SeparatorText("Idioma");
                // the text and the voices, each its own language (PlayerView::setLanguage / setVoiceLanguage)
                for (int which = 0; which < 2; ++which) {
                    const od::lang::Language now = which == 0 ? playerView.language : playerView.voiceLanguage;
                    ImGui::SetNextItemWidth(220);
                    if (ImGui::BeginCombo(which == 0 ? "texto" : "vozes", od::lang::displayName(now))) {
                        for (int k = 0; k < (which == 0 ? od::lang::kLanguageCount : od::lang::kVoiceLanguageCount); ++k) {
                            const auto l = od::lang::Language(k);
                            const bool have = playerView.packOffered(l);
                            if (!have) ImGui::BeginDisabled();
                            if (ImGui::Selectable(od::lang::displayName(l), int(now) == k)) {
                                if (which == 0) {
                                    playerView.setLanguage(l);
                                    od::saveConfigValue("lang", od::lang::code(playerView.language));
                                } else {
                                    playerView.setVoiceLanguage(l);
                                    od::saveConfigValue("voice_lang", od::lang::code(playerView.voiceLanguage));
                                }
                            }
                            if (!have) ImGui::EndDisabled();
                        }
                        ImGui::EndCombo();
                    }
                }
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Netplay")) { // app/netplay: the session, the players, why each ghost is (not) shown
            const od::net::SessionStatus st = netplay.status(SDL_GetTicksNS());
            if (netplay.sessionActive()) {
                ImGui::Text("papel: %s  (%s)", st.role == od::net::Role::Host ? "host" : "cliente",
                            od::net::connectionName(st.connection));
                ImGui::Text("porta UDP: %u   meu id: %u", unsigned(st.port), unsigned(st.localId));
            } else {
                ImGui::TextDisabled("netplay desligado (net= / --host / --join)");
            }
            if (!netplay.error().empty())
                ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "erro: %s", netplay.error().c_str());
            if (!st.text.empty()) ImGui::TextWrapped("%s", st.text.c_str());
            if (!st.players.empty() && ImGui::BeginTable("netpeers", 6, ImGuiTableFlags_Borders)) {
                ImGui::TableSetupColumn("id");
                ImGui::TableSetupColumn("nome");
                ImGui::TableSetupColumn("RTT");
                ImGui::TableSetupColumn("perda");
                ImGui::TableSetupColumn("ouvido");
                ImGui::TableSetupColumn("slot");
                ImGui::TableHeadersRow();
                for (const od::net::PlayerStatus& p : st.players) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::Text("%u", unsigned(p.playerId));
                    ImGui::TableNextColumn();
                    ImGui::Text("%s", p.name.c_str());
                    if (!p.address.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", p.address.c_str());
                    ImGui::TableNextColumn();
                    if (p.rttMs >= 0) ImGui::Text("%d ms", p.rttMs);
                    else ImGui::TextDisabled(p.address.empty() ? "via host" : "-");
                    ImGui::TableNextColumn();
                    if (p.lossPercent >= 0) ImGui::Text("%.1f %%", p.lossPercent);
                    else ImGui::TextDisabled("-");
                    ImGui::TableNextColumn();
                    if (p.lastHeardMs >= 0) ImGui::Text("%lld ms", (long long)p.lastHeardMs);
                    else ImGui::TextDisabled("-");
                    ImGui::TableNextColumn();
                    if (const int slot = netplay.slotOf(p.playerId); slot >= 0) ImGui::Text("%d", slot);
                    else ImGui::TextDisabled("nenhum");
                }
                ImGui::EndTable();
            }
            ImGui::SeparatorText("fantasmas");
            for (int slot = 0; slot < od::ghost::kMaxGhosts; ++slot) {
                const std::string source = netplay.slotSource(slot);
                if (source.empty()) continue;
                ImGui::Text("slot %d  %s: %s", slot, source.c_str(), ghosts.status(slot).c_str());
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

} // namespace od::app
