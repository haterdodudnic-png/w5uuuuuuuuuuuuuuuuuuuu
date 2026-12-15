# HomuraOS sobre Linux
Descompacte na RAIZ do repositório do Homura (sobrescreve lib/yutani.c, lib/text.c, apps/compositor.c).
- `linux-port/build.sh`  compila a SweetBliss UI (compositor, painel, terminal, apps) com glibc -> `build-linux/`
- `sudo linux-port/mkiso.sh`  gera `homuraos-linux.iso` (Ubuntu 24.04 + kernel Linux + SweetBliss). Login do sistema: homura/homura
- `.github/workflows/build-iso.yml`  faz tudo no GitHub Actions e publica a ISO como artefato.
Apps do Linux: a ISO inclui Firefox (repositório oficial da Mozilla, pt-BR), Mousepad, PCManFM, Evince, mpv e xterm.
Cada app roda pelo `xbridge` (Xvfb + openbox privados) dentro de uma janela da SweetBliss, com mouse/teclado repassados.
O menu do painel ganha "Apps do Linux" (gerado dos .desktop instalados) e há um atalho do Firefox na área de trabalho.
Limite: a janela do app X11 tem tamanho fixo (não redimensiona o app) e não há aceleração gráfica nem som integrado.
Problemas conhecidos: `file-browser --wallpaper` dá segfault (papel de parede); painel ainda não confirmado visualmente; teclado/mouse reais e /dev/fb0 reais não testados.
