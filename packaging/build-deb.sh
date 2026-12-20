#!/usr/bin/env bash
#
# build-deb.sh - gera o pacote Debian do transmitir-tela
#
# Instala em /usr (binário, .desktop com a permissão do KWin para criar telas
# virtuais, notificações do KDE, ícone e man pages em inglês e pt_BR). Não mexe
# nas configurações do usuário (~/.config/transmitir-tela/).
#
# Uso:  packaging/build-deb.sh            -> dist/transmitir-tela_<versão>-<revisão>_<arq>.deb
#       REVISION=2 packaging/build-deb.sh
#
# Instalar:    sudo apt install ./dist/transmitir-tela_<versão>-<revisão>_<arq>.deb
# Desinstalar: sudo apt remove transmitir-tela

set -euo pipefail
umask 022   # o dpkg-deb exige 0755 nas pastas do pacote

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${ROOT}/build-deb"
STAGE="${BUILD}/stage"
DIST="${ROOT}/dist"
PKG="transmitir-tela"
VERSION="$(sed -n 's/^project(transmitir-tela VERSION \([^ ]*\) .*/\1/p' "${ROOT}/CMakeLists.txt")"
REVISION="${REVISION:-1}"
ARCH="$(dpkg --print-architecture)"
DEBVERSION="${VERSION}-${REVISION}"
DEBFILE="${DIST}/${PKG}_${DEBVERSION}_${ARCH}.deb"

echo "-- Compilando ${PKG} ${DEBVERSION} (${ARCH})"
python3 "${ROOT}/tools/gerar_traducao.py" > /dev/null
FALTAM="$(python3 "${ROOT}/tools/textos_sem_traducao.py")"
[[ -z "${FALTAM}" ]] || { echo "erro: textos sem tradução em i18n/en.tsv:"; echo "${FALTAM}"; exit 1; }
cmake -S "${ROOT}" -B "${BUILD}" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr > /dev/null
cmake --build "${BUILD}" -j "$(nproc)"

# teste rápido: desenha a janela fora da tela, com configuração temporária e D-Bus próprio
TESTE="$(mktemp -d)"
timeout 60 dbus-run-session -- env QT_QPA_PLATFORM=offscreen XDG_CONFIG_HOME="${TESTE}" \
    TRANSMITIR_CAPTURA="${TESTE}/captura" "${BUILD}/transmitir-tela" --janela 2> /dev/null || true
[[ -s "${TESTE}/captura/janela-configuracoes.png" ]] || { echo "erro: a captura de teste falhou"; exit 1; }
rm -rf "${TESTE}"

echo "-- Montando"
rm -rf "${STAGE}"
DESTDIR="${STAGE}" cmake --install "${BUILD}" > /dev/null
strip --strip-unneeded "${STAGE}/usr/bin/${PKG}"
gzip -9n "${STAGE}/usr/share/man/man1/${PKG}.1" "${STAGE}/usr/share/man/pt_BR/man1/${PKG}.1"

DOC="${STAGE}/usr/share/doc/${PKG}"
mkdir -p "${DOC}"
cp "${ROOT}/README.md" "${DOC}/"
cat > "${DOC}/copyright" << EOF
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: transmitir-tela
Upstream-Contact: https://github.com/alexandreafz/transmitir-tela
Comment: Based on the knowledge of gnome-network-displays (GPL-3.0-or-later)
 and Chromium openscreen (BSD-3-Clause).

Files: *
Copyright: $(date +%Y) Alexandre Ferreira <alexandreafz@users.noreply.github.com>
License: GPL-3.0-or-later

License: GPL-3.0-or-later
 This program is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.
 .
 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.
 .
 On Debian systems, the complete text of the GNU General Public License
 version 3 can be found in "/usr/share/common-licenses/GPL-3".
EOF
gzip -9n -c > "${DOC}/changelog.gz" << EOF
${PKG} (${DEBVERSION}) unstable; urgency=low

  * Pacote gerado por packaging/build-deb.sh.

 -- Alexandre Ferreira <alexandreafz@users.noreply.github.com>  $(date -R)
EOF

# dependências das bibliotecas compartilhadas
SHLIBDIR="$(mktemp -d)"
mkdir -p "${SHLIBDIR}/debian"
printf "Source: %s\n\nPackage: %s\nArchitecture: any\n" "${PKG}" "${PKG}" > "${SHLIBDIR}/debian/control"
DEPENDS="$(cd "${SHLIBDIR}" && dpkg-shlibdeps -O "${STAGE}/usr/bin/${PKG}" 2>/dev/null | \
             sed -n 's/^shlibs:Depends=//p')"
rm -rf "${SHLIBDIR}"
[[ -n "${DEPENDS}" ]] || { echo "erro: dpkg-shlibdeps não achou as dependências"; exit 1; }

INSTALLED_SIZE="$(du -sk --exclude=DEBIAN "${STAGE}" | cut -f1)"
mkdir -p "${STAGE}/DEBIAN"
cat > "${STAGE}/DEBIAN/control" << EOF
Package: ${PKG}
Version: ${DEBVERSION}
Architecture: ${ARCH}
Maintainer: Alexandre Ferreira <alexandreafz@users.noreply.github.com>
Section: video
Priority: optional
Installed-Size: ${INSTALLED_SIZE}
Depends: ${DEPENDS}, pulseaudio-utils
Recommends: kwin-wayland, network-manager, qt6-wayland, kio-extras
Homepage: https://github.com/alexandreafz/transmitir-tela
Description: Cast the KDE Plasma screen to TVs over Wi-Fi (Google Cast and Miracast)
 Cast Screen (Transmitir Tela) lives in the Plasma system tray and sends the
 screen to a TV. KWin creates a new virtual screen for the TV, which shows up
 in Display Configuration like a monitor plugged in with HDMI (extend, mirror,
 position, scale). A "TV: ..." sound output sends the sound too.
 .
 Google Cast devices (Chromecast, Android TV, Google TV) use the Cast
 Streaming mirroring protocol; Samsung, LG and other TVs use Miracast over
 Wi-Fi Direct. While casting, screen saver, lock and sleep are inhibited and
 the connection is re-established automatically if it drops.
 .
 Interface in English or Brazilian Portuguese.
EOF

mkdir -p "${DIST}"
dpkg-deb --root-owner-group -Zxz --build "${STAGE}" "${DEBFILE}" > /dev/null
echo "-- Pacote: ${DEBFILE}"
dpkg-deb --info "${DEBFILE}" | sed -n '/Package:/,/Description:/p'
echo
echo "Instalar:    sudo apt install ${DEBFILE}"
echo "Desinstalar: sudo apt remove ${PKG}"
