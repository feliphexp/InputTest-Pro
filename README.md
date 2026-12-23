# InputTest-Pro — Calibrador de Deadzone, Drift, Snapback & HID Polling para Nintendo Switch

Ferramenta de diagnóstico e calibração de controles para Nintendo Switch (Atmosphère / Horizon OS), projetada para Joy-Cons originais e de terceiros, Pro Controllers, adaptadores via **Mission Control** / **sys-con**, controles GameCube e módulos analógicos **Hall Effect**.

---

## 1. Arquitetura e Restrições Reais

- **App Principal (`InputTest-Pro.nro`) em C++17 + `libnx` + `SDL2` / `SDL2_ttf`:**
  - Gráficos polares em tempo real para ambos os analógicos, rastro curto de amostras, heatmap de ruído no centro, envelope de circularidade (72 setores), linha temporal de jitter e histograma de latência.
  - **Zero alocações dinâmicas por frame:** todos os ring buffers (`StaticRingBuffer`), tabelas trigonométricas (`cos`/`sin` pré-calculados), matrizes de heatmap e o **atlas de glifos pré-renderizado** a partir da fonte compartilhada do sistema (`PlSharedFontType_Standard` via `pl:u`) são alocados uma única vez na inicialização.
- **Companion Overlay Opcional (`overlay/InputTest-Pro.ovl` via `libtesla`):**
  - Mantido propositalmente enxuto para respeitar o orçamento restrito de heap do `nx-ovlloader`: apenas monitora os sticks em tempo real durante o jogo e compara contra o perfil ativo salvo em `sdmc:/config/inputtest-pro/active_profile.ini`.
- **Separação de Matemática Pura:**
  - `source/telemetry.{hpp,cpp}` e `source/profile_exporter.{hpp,cpp}` não dependem de `libnx` nem de `SDL2`, permitindo compilar e executar testes unitários nativamente no PC (`g++` / `clang++`) antes de compilar para AArch64.

### Limitações do `hid` vs. Latência Real de Hardware (Transparência Técnica)
> **Importante:** O Horizon OS abstrai completamente a pilha de rádio Bluetooth e o barramento USB antes de entregar os estados ao `libnx` (`padUpdate` / `hid`).
> - O **`Effective Hz`** e os percentis **`delta_us` (Mean, Median, P95, P99)** medidos pelo InputTest-Pro refletem a **taxa efetiva de mudança de estado observada pelo software na fila do `hid`**, utilizando o contador de alta resolução do ARM (`armGetSystemTick()` / `armGetSystemTickFreq()`).
> - Isso é excelente para detectar **jitter Bluetooth**, interferência 2.4 GHz, gargalos de adaptadores/dongles e drops de pacotes, mas **não substitui um osciloscópio ou analisador USB** para medir latência ponta-a-ponta de rádio/botão físico.
> - Na aba `2. POLLING HID`, a interface separa explicitamente **Delta de Mudanças do `hid`** da **Cadência do Loop (`padUpdate` / VSync ~60Hz)**.

---

## 2. Estrutura do Projeto

```text
InputTest-Pro/
├── Makefile                    # Build .nro (devkitPro / devkitA64 / libnx) + alvo test-host
├── build.bat                   # Atalho de compilação via MSYS2 no Windows
├── README.md                   # Documentação, protocolos de teste e checklist
├── source/
│   ├── main.cpp                # Lifecycle, applet hooks, pad/hid multi-player, fail-safe exit
│   ├── telemetry.hpp/.cpp      # Ring buffers estáticos: polar, drift, snapback, circularidade, polling P95/P99
│   ├── rumble_test.hpp/.cpp    # HD Rumble (LRA), GC ERM, fallback controles terceiros e Stop All
│   ├── profile_exporter.hpp/.cpp # Cálculo de offset/deadzone/escala + escrita atômica JSON/INI/Backup
│   └── ui_renderer.hpp/.cpp    # Renderizador SDL2 com atlas de fonte estático e 4 abas
├── tests/
│   └── test_telemetry.cpp      # Suite de testes unitários no host PC (g++ / clang++)
└── overlay/
    ├── Makefile                # Build opcional do companion overlay (.ovl via libtesla)
    └── source/main.cpp         # Monitor leve in-game lendo active_profile.ini
```

---

## 3. Como Compilar

### Pré-requisitos (Switch `.nro`)
Instale o **devkitPro** com os pacotes de Nintendo Switch via `dkp-pacman`:
```bash
dkp-pacman -S switch-dev switch-sdl2 switch-sdl2_ttf switch-freetype switch-harfbuzz
```
> **Nota:** O Nintendo Switch utiliza a toolchain AArch64 (**`devkitA64`** + `$(DEVKITPRO)/libnx/switch_rules`), e não `DEVKITARM` (32-bit).

### Compilar o App Principal (`.nro`)
No terminal MSYS2 / Linux / macOS com `DEVKITPRO` configurado:
```bash
make
```
Ou no Windows, execute `build.bat`. Isso gera `InputTest-Pro.nro`.

### Executar Testes Unitários no Host (PC)
```bash
make test-host
# ou manualmente com clang++ / g++:
g++ -std=c++17 -Wall -Wextra -O2 -Isource \
    tests/test_telemetry.cpp source/telemetry.cpp source/profile_exporter.cpp source/rumble_test.cpp \
    -o build_host_tests && ./build_host_tests
```

### Compilar o Companion Overlay Opcional (`.ovl`)
Clone o `libtesla` em `overlay/lib/libtesla` (ou passe `LIBTESLA_DIR=/caminho/para/libtesla`):
```bash
make -C overlay
# ou apontando para um checkout existente:
make -C overlay LIBTESLA_DIR=/caminho/para/libtesla
```

---

## 4. Instalação no Cartão SD

1. Copie `InputTest-Pro.nro` para:
   ```text
   sdmc:/switch/InputTest-Pro/InputTest-Pro.nro
   ```
2. *(Opcional)* Se compilou o companion overlay, copie `overlay/InputTest-Pro.ovl` para:
   ```text
   sdmc:/switch/.overlays/InputTest-Pro.ovl
   ```
3. Abra pelo Homebrew Menu (preferencialmente via **Title Override**, segurando `R` ao abrir um jogo, para acesso irrestrito à memória e melhor desempenho).

---

## 5. Protocolo de Testes Recomendado

### A. Teste de Drift (Aba `1. POLAR & DRIFT`)
1. Apoie o console ou controle sobre uma superfície plana e **não toque nos analógicos**.
2. *(Opcional)* Use `ZL` para escolher a duração da amostragem (**3s, 4s ou 5s**; padrão 4s) e `Up/Down` para ajustar o anel de deadzone de referência.
3. Pressione **`X`** para iniciar a coleta de repouso e aguarde a barra completar 100%.
4. Analise `Off (X, Y)`, `Peak`, `RMS` (ruído de potenciômetro/Hall) e `% > DZ`.
   - **Hall Effect saudável:** `RMS < 0.005`, `Peak < 0.03`.
   - **Potenciômetro com desgaste inicial:** `Peak` entre `0.04` e `0.10` ou centro deslocado constante.

### B. Teste de Snapback (Aba `1. POLAR & DRIFT`)
1. Empurre o analógico até o batente (`100%`) em uma direção (Esq., Dir., Cima, Baixo e diagonais).
2. **Solte bruscamente** (deixe o analógico voltar sozinho por mola, sem acompanhar com o polegar).
3. Repita 5–10 vezes. O detector identifica automaticamente a sequência `>= 85% -> cruza 0 -> overshoot no lado oposto (-X%)` dentro da janela rápida (`< 220 ms`).
4. O marcador vermelho no gráfico polar exibe o último ponto de overshoot e o cartão mostra o pior overshoot (`Pior: -XX.X%`).

### C. Teste de Circularidade (Aba `1. POLAR & DRIFT`)
1. Pressione **`Y`** para limpar medições anteriores.
2. Gire cada analógico lentamente **2 a 3 voltas completas em 360°** encostado na borda física até atingir `100% (72/72)` de cobertura.
3. Observe `Erro Med %`, `Max %` e `Raio Med`:
   - Controles calibrados/Hall Effect bem ajustados tipicamente ficam abaixo de `6–8%` de erro médio.
   - Controles de terceiros com "gate" quadrado tendem a exceder `12–18%` nas diagonais (destacadas em laranja).

### D. Teste de Polling & Jitter (Aba `2. POLLING HID`)
1. Pressione **`Y`** para limpar o buffer.
2. Mova um dos analógicos continuamente em círculos suaves por ~5 segundos para gerar mudanças contínuas de estado no `hid`.
3. Verifique `Effective Hz`, `P95`, `P99`, `Jitter Std` e o selo de estabilidade (`ESTAVEL` / `MODERADO` / `INSTAVEL`).

### E. Teste de Vibração / HD Rumble (Aba `3. HD RUMBLE`)
1. Ajuste `amp_low`, `freq_low` (`45–320 Hz`), `amp_high`, `freq_high` (`85–640 Hz`) e canal (`L`, `R`, `L+R`).
2. Dispare **Pulso Curto (`A`)**, **Pulso Duplo (`X`)**, **Varredura (`Y`)** ou **Contínuo (`ZR`, com auto-corte de 8s)**.
3. **Fail-safe imediato:** pressione **`-`** (ou **`+`** enquanto vibra), troque de aba ou saia para o HOME que todos os atuadores são zerados instantaneamente.

---

## 6. Arquivos Exportados e Remapeamento Rápido

Na aba **`4. EXPORTAR`**, pressione **`A`** para gravar atomicamente (`.tmp` + `fflush`/`fsync` + `rename` seguro para FAT32/`sdmc:`):

- `sdmc:/config/inputtest-pro/profiles/<controller_layout>.json` — Relatório completo com telemetria (drift, snapback, circularidade, polling HID) e calibração sugerida (`center_offset`, `inner_deadzone`, `uncompensated_deadzone`, `outer_scale`).
- `sdmc:/config/inputtest-pro/profiles/<controller_layout>_remap.ini` — Arquivo estruturado e comentado com valores prontos em normalizado (`0..1`), bruto (`0..32767`) e porcentagem (`%`), incluindo blocos de referência comentados para **sys-con** e **Mission Control**.
  > **Aviso:** O schema exato de arquivos de configuração de plugins da comunidade (`sys-con`, `Mission Control`, etc.) muda entre versões. **Sempre confira a documentação da versão instalada** antes de copiar ou aplicar chaves diretamente na pasta do plugin.
- `sdmc:/config/inputtest-pro/active_profile.ini` — Resumo enxuto lido pelo companion overlay `.ovl`.
- `sdmc:/config/inputtest-pro/backups/<controller_layout>_backup.json` — Backup atômico automático antes de sobrescrever ou resetar (`X` realiza Backup & Reset para perfil neutro).

---

## 7. Checklist de Validação no Console Real

Antes de liberar ou aplicar qualquer perfil em produção, valide no Nintendo Switch:

- [ ] **Modo Handheld & Troca Docked/Handheld:**
  - [ ] Abrir em modo Handheld, encaixar no Dock e retirar do Dock verificando atualização do indicador `DOCKED`/`HANDHELD` no cabeçalho sem travamento ou perda de input.
  - [ ] Confirmar que qualquer vibração ativa é encerrada automaticamente ao acoplar/desacoplar ou perder foco (`HOME` / menu Tesla).
- [ ] **Múltiplos Players (`Y` na aba Exportar):**
  - [ ] Conectar Joy-Con Dual + Pro Controller simultaneamente, alternar entre `Slot: AUTO`, `PLAYER 1` e `PLAYER 2`, e confirmar leitura independente de cada controle.
- [ ] **Reconexão Bluetooth / Desconexão Abrupta:**
  - [ ] Desligar o controle Bluetooth (ou desconectar USB) durante o teste polar e durante o teste de vibração; confirmar que o app exibe estado desconectado, para a vibração sem erro e retoma normalmente ao reconectar.
- [ ] **Controles Terceiros / Mission Control / Adaptadores sem HD Rumble:**
  - [ ] Testar um controle Bluetooth via Mission Control (ex.: DualSense/Xbox) ou adaptador genérico; confirmar que a aba `HD RUMBLE` identifica corretamente a limitação/fallback sem travar ou gerar erro fatal de IPC.
- [ ] **Fail-Safe de Saída (`+` / HOME):**
  - [ ] Iniciar vibração contínua (`ZR`), pressionar `-` (deve parar imediatamente) e repetir pressionando `+` (1º toque para vibração, 2º toque sai com atuadores zerados).
  - [ ] Iniciar vibração contínua (`ZR`) e pressionar `HOME` — a vibração deve cessar imediatamente via `AppletHookType_OnFocusState`.
- [ ] **Persistência Atômica no SD:**
  - [ ] Exportar perfil (`A`), verificar criação de `.json`, `_remap.ini` e `active_profile.ini` sem sobrar arquivos `.tmp`.
  - [ ] Exportar novamente e confirmar que o perfil anterior foi preservado em `sdmc:/config/inputtest-pro/backups/`.
  - [ ] Testar `Backup & Reset (X)` e abrir o companion overlay `.ovl` (se instalado) confirmando a leitura do perfil atualizado.
