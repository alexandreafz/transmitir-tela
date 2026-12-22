# Transmitir Tela (Cast Screen)

🇺🇸 [English](#-english) · 🇧🇷 [Português](#-português)

---

## 🇺🇸 English

**Cast Screen** sends the **KDE Plasma** screen to a **TV over Wi-Fi**, and the TV
behaves like **a monitor plugged in with an HDMI cable**: KWin creates a new screen
for it, which shows up in *System Settings → Display Configuration*, where you can
extend, mirror, position and scale it — and Plasma remembers the arrangement.
The sound goes along through a **"TV: …" sound output** in the volume control.

Written in C++/Qt 6 and KDE Frameworks, it lives in the Plasma system tray.

| TVs | How |
|---|---|
| **Google Cast** — Chromecast, Android TV, Google TV (Mi Box, Sony, TCL, Philips…) | Cast Streaming mirroring (the same protocol Chrome uses to cast a tab), low latency |
| **Miracast** — Samsung (Screen Mirroring / Smart View), LG (Screen Share) and others | Wi-Fi Display over Wi-Fi Direct, through NetworkManager |

![Settings](docs/window-settings.png)

### Features

- **The TV is a real screen** (KWin virtual output) — or mirror an existing screen.
- **Sound** through a PipeWire "TV: …" output (Opus on Cast, AAC on Miracast); optionally becomes the default output while casting and the previous one comes back at the end.
- **So the cast does not drop:** inhibits screen saver, lock and sleep; reconnects by itself (keeping the screen and its arrangement); resends lost video packets when the TV asks; detects a silent receiver.
- Hardware video encoding when available (VA-API, through KPipeWire).
- Tray icon with symbolic/light/dark/logo/custom-file options; close/minimize to tray, start hidden, start with the system.
- Built-in **help explaining which ufw ports to open**, with copy and *Allow now* buttons.
- English and Brazilian Portuguese.

### 📥 Download (no building needed)

Get the `.deb` from the [latest release](https://github.com/alexandreafz/transmitir-tela/releases/latest) and install it:

```sh
sudo apt install ./transmitir-tela_0.1.11-1_amd64.deb
```

Requires KDE Plasma 6 on **Wayland**.

> [!NOTE]
> Cast Screen **was only tested on Debian 13.8** (KDE Plasma 6). It should work on other distributions and versions, but it was not tested. Google Cast was tested with a Xiaomi Mi Box; Miracast was tested with one Samsung TV (65" Crystal UHD, DU7700), with the computer on a 2.4 GHz Wi-Fi network — on 5 GHz that TV did not join. **LG and other brands were not tested.** Miracast needs your user in the `netdev` group (check with `groups`) so that the TV can create the direct network; otherwise the computer creates it, and that Samsung leaves after 30 seconds.

### Firewall (ufw)

- **Google Cast: nothing to open.** The computer opens the connections; the answers come back on them.
- **Miracast:**

```sh
sudo ufw allow 7236/tcp comment 'Cast Screen: Miracast RTSP'
sudo ufw allow 67/udp   comment 'Cast Screen: Miracast DHCP (Wi-Fi Direct)'
sudo ufw allow 53/udp   comment 'Cast Screen: Miracast DNS (Wi-Fi Direct)'
sudo ufw allow 19001/udp comment 'Cast Screen: Miracast RTCP'
sudo ufw reject 9999/tcp comment 'Cast Screen: Miracast Samsung'
```

### Build from source

Debian 13 / KDE Plasma 6:

```sh
sudo apt install cmake extra-cmake-modules g++ qt6-base-dev qt6-wayland-dev libqt6svg6-dev \
  libkf6statusnotifieritem-dev libkf6notifications-dev libkf6dnssd-dev libkf6coreaddons-dev \
  libkf6dbusaddons-dev libkf6crash-dev libkpipewire-dev plasma-wayland-protocols \
  libpipewire-0.3-dev libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libssl-dev
packaging/build-deb.sh            # → dist/transmitir-tela_<version>_amd64.deb
```

Other distributions: `cmake -B build && cmake --build build && sudo cmake --install build`.
KWin only allows the virtual screen for programs whose installed `.desktop` file declares
`X-KDE-Wayland-Interfaces=zkde_screencast_unstable_v1` — so run the installed program.

### Credits

Based on the knowledge of [gnome-network-displays](https://gitlab.gnome.org/GNOME/gnome-network-displays)
(GPL-3.0; Cast control channel, Miracast/Wi-Fi Display negotiation) and Chromium's
[openscreen](https://chromium.googlesource.com/openscreen) (BSD; Cast Streaming RTP/RTCP and encryption).

### ☕ Support the project

If Cast Screen helped you, consider buying me a coffee:

<a href="https://buymeacoffee.com/alexandreafz"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy me a coffee" height="60" width="217"></a>

### Author and license

Made by **Alexandre Ferreira** — <https://github.com/alexandreafz/alexandreafz>

License: [GNU GPL version 3 or later](LICENSE).

---

## 🇧🇷 Português

O **Transmitir Tela** manda a tela do **KDE Plasma** para uma **TV pelo Wi-Fi**, e a TV
se comporta como **um monitor ligado por cabo HDMI**: o KWin cria uma tela nova para ela,
que aparece em *Configurações do sistema → Telas*, onde dá para estender, espelhar,
posicionar e mudar a escala — e o Plasma lembra o arranjo.
O som vai junto pela **saída de som "TV: …"** do controle de volume.

Feito em C++/Qt 6 e KDE Frameworks, fica na bandeja do Plasma.

| TVs | Como |
|---|---|
| **Google Cast** — Chromecast, Android TV, Google TV (Mi Box, Sony, TCL, Philips…) | Espelhamento Cast Streaming (o mesmo protocolo do Chrome ao transmitir uma aba), atraso baixo |
| **Miracast** — Samsung (Espelhamento de tela / Smart View), LG (Screen Share) e outras | Wi-Fi Display pelo Wi-Fi Direct, via NetworkManager |

![Configurações](docs/janela-configuracoes.png)

### Recursos

- **A TV é uma tela de verdade** (saída virtual do KWin) — ou espelhe uma tela existente.
- **Som** pela saída "TV: …" do PipeWire (Opus no Cast, AAC no Miracast); pode virar a saída padrão enquanto transmite, e a anterior volta no fim.
- **Para a transmissão não cair:** impede descanso de tela, bloqueio e suspensão; reconecta sozinho (mantendo a tela e o arranjo); reenvia pacotes de vídeo perdidos quando a TV pede; percebe quando o receptor fica calado.
- Codificação de vídeo pela placa de vídeo quando disponível (VA-API, via KPipeWire).
- Ícone da bandeja simbólico/claro/escuro/logo/arquivo próprio; fechar/minimizar para a bandeja, iniciar oculto, iniciar com o sistema.
- **Ajuda explicando quais portas liberar no ufw**, com botões de copiar e *Liberar agora*.
- Português do Brasil e inglês.

### 📥 Baixar (sem compilar)

Pegue o `.deb` na [versão mais recente](https://github.com/alexandreafz/transmitir-tela/releases/latest) e instale:

```sh
sudo apt install ./transmitir-tela_0.1.11-1_amd64.deb
```

Requer KDE Plasma 6 em **Wayland**.

> [!NOTE]
> O Transmitir Tela **só foi testado no Debian 13.8** (KDE Plasma 6). Em outras distribuições e versões deve funcionar, mas não foi testado. O Google Cast foi testado com um Xiaomi Mi Box; O Miracast foi testado com uma TV Samsung (Crystal UHD de 65", DU7700), com o computador numa rede Wi-Fi de 2,4 GHz — em 5 GHz essa TV não entrava. **LG e outras marcas não foram testadas.** O Miracast precisa do seu usuário no grupo `netdev` (confira com `groups`) para que a TV crie a rede direta; sem isso é o computador que cria, e essa Samsung sai depois de 30 segundos.

### Firewall (ufw)

- **Google Cast: nada a liberar.** É o computador que abre as conexões; as respostas voltam por elas.
- **Miracast:**

```sh
sudo ufw allow 7236/tcp comment 'Transmitir Tela: Miracast RTSP'
sudo ufw allow 67/udp   comment 'Transmitir Tela: Miracast DHCP (Wi-Fi Direct)'
sudo ufw allow 53/udp   comment 'Transmitir Tela: Miracast DNS (Wi-Fi Direct)'
sudo ufw allow 19001/udp comment 'Transmitir Tela: Miracast RTCP'
sudo ufw reject 9999/tcp comment 'Transmitir Tela: Miracast Samsung'
```

### Compilar a partir do código

Debian 13 / KDE Plasma 6:

```sh
sudo apt install cmake extra-cmake-modules g++ qt6-base-dev qt6-wayland-dev libqt6svg6-dev \
  libkf6statusnotifieritem-dev libkf6notifications-dev libkf6dnssd-dev libkf6coreaddons-dev \
  libkf6dbusaddons-dev libkf6crash-dev libkpipewire-dev plasma-wayland-protocols \
  libpipewire-0.3-dev libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libssl-dev
packaging/build-deb.sh            # → dist/transmitir-tela_<versão>_amd64.deb
```

Outras distribuições: `cmake -B build && cmake --build build && sudo cmake --install build`.
O KWin só libera a tela virtual para programas cujo `.desktop` instalado declare
`X-KDE-Wayland-Interfaces=zkde_screencast_unstable_v1` — por isso, rode o programa instalado.

### Créditos

Baseado no conhecimento do [gnome-network-displays](https://gitlab.gnome.org/GNOME/gnome-network-displays)
(GPL-3.0; canal de controle do Cast, negociação Miracast/Wi-Fi Display) e do
[openscreen](https://chromium.googlesource.com/openscreen) do Chromium (BSD; RTP/RTCP e criptografia do Cast Streaming).

### ☕ Apoie o projeto

Se o Transmitir Tela te ajudou, considere me pagar um café:

<a href="https://buymeacoffee.com/alexandreafz"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Me pague um café" height="60" width="217"></a>

### Autor e licença

Feito por **Alexandre Ferreira** — <https://github.com/alexandreafz/alexandreafz>

Licença: [GNU GPL versão 3 ou posterior](LICENSE).
