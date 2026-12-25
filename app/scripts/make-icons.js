'use strict';

// Makes the app's icon files from Solstice's mark. Run it with
// `npm run icons` after changing either drawing, and commit what it writes:
//
//   assets/solstice.svg   the mark
//   build/icon-small.svg  the same ring, bolder, for 32 pixels and less
//
//   build/icon.ico  Windows: the program, its installer, shortcuts and tray
//   build/icon.png  Linux: the AppImage, and the window
//
// electron-builder finds both by their names. Electron draws them, so making
// them needs nothing the app doesn't have already.

const fs = require('node:fs');
const path = require('node:path');

const SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256];
const SMALL = 32;
const BUILD = path.join(__dirname, '..', 'build');
const MARK = path.join(__dirname, '..', '..', 'assets', 'solstice.svg');

// One picture of an .ico as an uncompressed bitmap: a header that counts the
// height twice, the pixels bottom row first as BGRA, and a mask that is unused
// since the pixels say themselves how see-through they are. Windows reads the
// small sizes this way everywhere; only the 256 one is a PNG.
function bitmap(size, rgba) {
  const header = Buffer.alloc(40);
  header.writeUInt32LE(40, 0);
  header.writeInt32LE(size, 4);
  header.writeInt32LE(size * 2, 8);
  header.writeUInt16LE(1, 12);
  header.writeUInt16LE(32, 14);
  const pixels = Buffer.alloc(size * size * 4);
  for (let y = 0; y < size; y += 1) {
    for (let x = 0; x < size; x += 1) {
      const from = (y * size + x) * 4;
      const to = ((size - 1 - y) * size + x) * 4;
      pixels[to] = rgba[from + 2];
      pixels[to + 1] = rgba[from + 1];
      pixels[to + 2] = rgba[from];
      pixels[to + 3] = rgba[from + 3];
    }
  }
  const mask = Buffer.alloc(Math.ceil(size / 32) * 4 * size);
  header.writeUInt32LE(pixels.length + mask.length, 20);
  return Buffer.concat([header, pixels, mask]);
}

function ico(pictures) {
  const head = Buffer.alloc(6 + 16 * pictures.length);
  head.writeUInt16LE(1, 2);
  head.writeUInt16LE(pictures.length, 4);
  let offset = head.length;
  pictures.forEach(({ size, data }, i) => {
    const at = 6 + 16 * i;
    head[at] = size % 256;
    head[at + 1] = size % 256;
    head.writeUInt16LE(1, at + 4);
    head.writeUInt16LE(32, at + 6);
    head.writeUInt32LE(data.length, at + 8);
    head.writeUInt32LE(offset, at + 12);
    offset += data.length;
  });
  return Buffer.concat([head, ...pictures.map((p) => p.data)]);
}

async function main() {
  const { app, BrowserWindow } = require('electron');
  await app.whenReady();
  const window = new BrowserWindow({ show: false, webPreferences: { sandbox: true } });
  await window.loadURL('about:blank');
  const draw = (file, size) => {
    const url = `data:image/svg+xml;base64,${fs.readFileSync(file).toString('base64')}`;
    return window.webContents.executeJavaScript(`(async () => {
      const image = new Image(${size}, ${size});
      image.src = ${JSON.stringify(url)};
      await image.decode();
      const canvas = document.createElement('canvas');
      canvas.width = canvas.height = ${size};
      const context = canvas.getContext('2d');
      context.drawImage(image, 0, 0, ${size}, ${size});
      return {
        rgba: Array.from(context.getImageData(0, 0, ${size}, ${size}).data),
        png: canvas.toDataURL('image/png').split(',')[1],
      };
    })()`);
  };

  const pictures = [];
  for (const size of SIZES) {
    const { rgba, png } = await draw(size <= SMALL ? path.join(BUILD, 'icon-small.svg') : MARK, size);
    pictures.push({ size, data: size === 256 ? Buffer.from(png, 'base64') : bitmap(size, rgba) });
  }
  fs.writeFileSync(path.join(BUILD, 'icon.ico'), ico(pictures));
  fs.writeFileSync(path.join(BUILD, 'icon.png'), Buffer.from((await draw(MARK, 512)).png, 'base64'));
  app.quit();
}

main().catch((error) => {
  console.error(error);
  process.exit(1);
});
