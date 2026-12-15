      - name: Preparar código-fonte e linux-port
        run: |
          mkdir -p _extracted
          unzip -q -o *.zip -d _extracted
          SRC_DIR=$(find _extracted -type d -name "base" -exec dirname {} \; | head -n 1)
          if [ -n "$SRC_DIR" ]; then
            cp -rn "$SRC_DIR"/. .
          else
            cp -rn _extracted/. .
          fi
          rm -rf _extracted
          cp -r .github/workflows/linux-port ./linux-port
          sed -i 's/\r$//' ./linux-port/*.sh
          chmod +x ./linux-port/*.sh
          ls -la base/usr/include/sys/fswait.h || find . -maxdepth 4 -name "fswait.h"
