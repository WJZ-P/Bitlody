// Bitlody's meter note and folded-page document. Only regenerating assets needs Node
// and @resvg/resvg-js (2.6.2); the app and site use the checked-in images.
//   node tools/icons/make_app_icon.cjs <icon folder> [site image folder]
'use strict';
const { Resvg } = require('@resvg/resvg-js');
const fs = require('node:fs');
const path = require('node:path');

const rows = [
    '.....##...',
    '.....####.',
    '.....#####',
    '.....##.##',
    '.....##..#',
    '.....##...',
    '.....##...',
    '..#####...',
    '.######...',
    '#######...',
    '######....',
    '.####.....',
];
const colours = ['#ff978b', '#ffa086', '#ffb679', '#ffc675', '#fdce7b', '#f6d97f',
                 '#e8de83', '#cbe38b', '#afe497', '#93e3a6', '#84dfb1', '#75dbad'];
const cells = [];
rows.forEach((line, y) => [...line].forEach((ch, x) => { if (ch === '#') cells.push([x, y]); }));

const rect = (x, y, w, h, fill, r = 0, opacity = 1) =>
    `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" fill="${fill}" opacity="${opacity}"/>`;
const outline = (x, y, w, h, r, width, stroke, opacity) =>
    `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" fill="none" stroke="${stroke}" stroke-width="${width}" opacity="${opacity}"/>`;
const shape = (d, fill, opacity = 1) => `<path d="${d}" fill="${fill}" opacity="${opacity}"/>`;
const group = (transform, body) => `<g transform="${transform}">${body}</g>`;
const paint = name => `url(#${name})`;
const blur = (id, sigma) =>
    `<filter id="${id}" x="-80%" y="-80%" width="260%" height="260%" color-interpolation-filters="sRGB"><feGaussianBlur stdDeviation="${sigma}"/></filter>`;
const diffuse = (id, body, opacity) => `<g opacity="${opacity}" filter="${paint(id)}">${body}</g>`;

function gradient(id, stops, dx = 0, dy = 1) {
    const colours = stops.map(([t, c, a = 1]) => `<stop offset="${t}" stop-color="${c}" stop-opacity="${a}"/>`);
    return `<linearGradient id="${id}" x1="0" y1="0" x2="${dx}" y2="${dy}">${colours.join('')}</linearGradient>`;
}

function shade(hex, a) {
    const channels = hex.slice(1).match(/../g).map(x => parseInt(x, 16));
    return '#' + channels.map(v => Math.round(a < 0 ? v * (1 + a) : v + (255 - v) * a).toString(16).padStart(2, '0')).join('');
}

function meter() {
    const heights = [4, 7, 10, 8, 6, 4, 6, 8, 5, 3, 5, 7, 4, 2];
    let bars = '';
    for (const [j, height] of heights.entries()) {
        for (let k = 0; k < height; ++k) {
            const x = 256 + (j - 7) * 30 + 3, y = 435 - k * 30;
            const a = (.70 + .3 * k / height) * (j === 0 || j === 13 ? .78 : 1);
            bars += rect(x, y, 24, 24, '#9dbccf', 3.6, .122 * a);
            bars += outline(x + .6, y + .6, 22.8, 22.8, 3.3, 1.05, '#99bace', .08 * a);
        }
    }
    return `<g opacity=".8">${bars}</g>`;
}

// Orthographic projection of a 10 x 12 array of illuminated keys on a 512-unit tile.
function projection() {
    const rad = Math.PI / 180, yaw = 17 * rad, tilt = 17.5 * rad, roll = 1.5 * rad;
    const co = Math.cos(roll), si = Math.sin(roll), height = 17.5;
    const a = Math.cos(yaw), b = -Math.sin(yaw) * Math.sin(tilt), d = Math.cos(tilt);
    const dx = height * Math.tan(yaw), dy = height * Math.sin(tilt) / (a * d);
    const zoom = x => Math.round(x * 1.01 * 1000) / 1000;
    const A = zoom(a * co - b * si), B = zoom(a * si + b * co), C = zoom(-d * si), D = zoom(d * co);
    const x = 256 - A * (160 + dx / 2) - C * (192 + dy / 2), y = 250 - B * (160 + dx / 2) - D * (192 + dy / 2);
    const project = (body, sx = 0, sy = 0) =>
        group(`matrix(${A} ${B} ${C} ${D} ${(x + sx).toFixed(3)} ${(y + sy).toFixed(3)})`, body);
    return { dx, dy, project };
}

// Sweep the rounded front along the depth vector. The two exposed faces meet on a narrow bevel.
function sides(y, w, r, dx, dy) {
    const length = Math.hypot(dx, dy), h = dx / length, k = dy / length, m = w - r;
    const a = [m + r*k, r - r*h], b = [r - r*k, m + r*h];
    const shift = ([u, v]) => [u + dx, v + dy];
    const arc = ' A' + r + ' ' + r + ' 0 0 1 ';
    const right = [w, m], bottom = [m, w], u = [w + .01, m - .05], l = [m - .05, w + .01];
    const side = 'M' + a + ' L' + shift(a) + arc + shift([w, r]) + ' L' + shift(right);
    let body = shape(side + arc + shift(bottom) + ' L' + shift([r, w]) + arc + shift(b) + ' L' + b + ' L' + [r, r] + ' Z', paint('y'+y));
    body += shape(side + ' L' + right + ' L' + [m, r] + ' Z', paint('x'+y));
    body += shape('M' + u + ' L' + shift(u) + arc + shift(l) + ' L' + l + ' Z', paint('corner'+y), .96);
    const hinge = m + r * .724;
    body += shape(`M${hinge-.44} ${hinge+.44} l${dx} ${dy} l.9 -.9 l-${dx} -${dy}Z`, '#fff', .135);
    body += shape('M' + a + ' L' + shift(a) + arc + shift([w, r]) + ' L' + [w, r] + 'Z', '#fff2cf', .12);
    return body;
}

function note(size) {
    // Hint the smallest mark by hand: each grid point is a physical pixel.
    if (size <= 16) return cells.map(([x, y]) => rect(96 + 32*x, 64 + 32*y, 32, 32, colours[y])).join('');

    const { dx, dy, project } = projection();
    const w = size <= 32 ? 30.25 : 27.2, r = size <= 32 ? 2.1 : 4.35, pad = (32 - w) / 2;
    let defs = gradient('shine', [[0,'#ffffff',.96],[.25,'#ffffff',.52],[.52,'#ffffff',.08],[.78,'#f8ffed',.11],[1,'#ffffff',.53]], .15, 1);
    defs += blur('soft',18) + blur('glow',6.2) + blur('contact',6.8) + blur('broad',30);
    for (const [j, c] of colours.entries()) {
        defs += gradient('cap'+j, [[0,shade(c,.55)],[.25,shade(c,.24)],[.59,shade(c,.06)],[.88,c],[1,shade(c,.22)]], .08,1);
        defs += gradient('x'+j, [[0,shade(c,-.20)],[.48,shade(c,-.285)],[1,shade(c,-.48)]], .24,.98);
        defs += gradient('y'+j, [[0,shade(c,-.36)],[.5,shade(c,-.48)],[1,shade(c,-.60)]], .30,.95);
        defs += gradient('corner'+j, [[0,shade(c,-.09)],[1,shade(c,-.48)]], .4,.81);
    }
    let mask = '', halo = '', faces = '', walls = '', lights = '';
    const order = [...cells].sort(([x,y],[u,v]) => dx * (x-u) + dy * (y-v));
    for (const [x,y] of order) {
        const at = body => group(`translate(${x*32 + pad} ${y*32 + pad})`, body);
        mask += at(rect(dx,dy,w,w,'#030c12',r));
        halo += at(rect(.25,.25,w-.5,w-.5,colours[y],r));
        lights += at(rect(1,1,w-2,w-2,colours[y],r-.5));
        walls += at(sides(y, w, r, dx, dy));
        let face = rect(0,0,w,w,paint('cap'+y),r);
        face += outline(.8,.8,w-1.6,w-1.6,r-.5,1.6,paint('shine'),.89);
        face += rect(2.35,1.7,w-4.7,5.3,'#fff',2.4,.325);
        face += rect(3.9,1.45,w-8,1.3,'#fff',.65,.43);
        face += rect(1.6,4.2,1.35,w-8.4,'#fffff4',.6,.14);
        face += rect(3.8,w-2.6,w-7.6,.95,'#fff',.45,.24);
        faces += at(face);
    }
    return '<defs>' + defs + '</defs>' + diffuse('contact',project(mask,4,5),.9)
        + diffuse('broad',project(halo),.18) + diffuse('soft',project(halo),.48) + project(walls)
        + diffuse('glow',project(halo),.33) + project(faces) + diffuse('glow',project(lights),size <= 32 ? .28 : .105);
}

function render(size, song = false) {
    const panel = gradient('panel', [[0,'#415767'],[.45,'#293c49'],[1,'#16212c']], .36,1);
    let defs = panel + gradient('base', [[0,'#334351'],[.6,'#14202b'],[1,'#0c1620']], .2,1);
    defs += gradient('edge', [[0,'#ffffff',.51],[.32,'#b4d3e9',.12],[.8,'#5f8094',.15],[1,'#99bccb',.24]], .18,1);
    let body;
    if (song) {
        // Use the same lights on a narrower folded sheet, so documents differ from the app.
        const paper = 'M92 8H332L452 128V472Q452 504 420 504H92Q60 504 60 472V40Q60 8 92 8Z';
        defs += gradient('fold', [[0,'#b7cfda'],[1,'#728893']], .3,1);
        body = shape(paper, paint('panel')) + shape('M332 8V100Q332 128 360 128H452Z', paint('fold'));
        if (size >= 48) body += group('translate(64 122) scale(.75)', meter());
        body += group(size <= 24 ? 'translate(32 62) scale(.875)' : 'translate(66 98) scale(.7421875)', note(size <= 24 ? 16 : size));
    } else {
        const rim = size > 40 ? 10 : 0;
        body = rect(0,0,512,512,paint('base'),116) + rect(0,0,512,512-rim,paint('panel'),116);
        if (rim) body += outline(1.6,1.6,508.8,508.8-rim,114,3,paint('edge'),.83) + outline(4,4,504,504-rim,112,2.1,'#e6f0f7',.045);
        if (size >= 48) body += meter();
        body += note(size);
    }
    const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="${size}" height="${size}" viewBox="0 0 512 512"><defs>${defs}</defs>${body}</svg>`;
    return new Resvg(svg, { font: { loadSystemFonts: false } }).render();
}

// ICO stores one PNG for each size; width/height zero means 256.
function ico(png) {
    const sizes = [...png.keys()].filter(size => size <= 256);
    const header = Buffer.alloc(6 + sizes.length * 16);
    header.writeUInt16LE(1, 2);
    header.writeUInt16LE(sizes.length, 4);
    let offset = header.length;
    sizes.forEach((size, i) => {
        const at = 6 + 16*i;
        header[at] = header[at+1] = size % 256;
        header.writeUInt16LE(1, at+4);
        header.writeUInt16LE(32, at+6);
        header.writeUInt32LE(png.get(size).length, at+8);
        header.writeUInt32LE(offset, at+12);
        offset += png.get(size).length;
    });
    return Buffer.concat([header, ...sizes.map(n => png.get(n))]);
}

// The two small macOS document images use planar ARGB in runs of up to 128 bytes.
function argb(image) {
    const rgba = image.pixels, parts = [Buffer.from('ARGB')];
    for (const channel of [3,0,1,2]) {
        for (let start = 0; start < rgba.length; start += 4*128) {
            const count = Math.min(128, (rgba.length - start) / 4);
            const run = Buffer.alloc(count+1);
            run[0] = count-1;
            for (let i = 0; i < count; ++i) {
                const a = rgba[start+4*i+3], value = rgba[start+4*i+channel];
                run[i+1] = a && channel !== 3 ? Math.min(255, Math.round(255*value/a)) : value;
            }
            parts.push(run);
        }
    }
    return Buffer.concat(parts);
}

function icns(png) {
    const chunk = (kind, data) => {
        const head = Buffer.alloc(8);
        head.write(kind);
        head.writeUInt32BE(data.length + 8, 4);
        return Buffer.concat([head, data]);
    };
    const parts = [chunk('ic04', argb(render(16,true))), chunk('ic05', argb(render(32,true)))];
    for (const [kind, size] of Object.entries({ic11:32, ic12:64, ic07:128, ic08:256, ic13:256, ic09:512, ic14:512, ic10:1024}))
        parts.push(chunk(kind, png.get(size)));
    return chunk('icns', Buffer.concat(parts));
}

const [icons, site] = process.argv.slice(2);
if (!icons) throw new Error('usage: make_app_icon.cjs <icon folder> [site image folder]');
fs.mkdirSync(icons, { recursive: true });
const write = (dir, name, data) => fs.writeFileSync(path.join(dir, name), data);
for (const n of [16,24,32,48,64,96,192,1024]) write(icons, 'icon-'+n+'.png', render(n).asPng());
if (site) {
    fs.mkdirSync(site, { recursive: true });
    for (const n of [32,180]) write(site, 'icon-'+n+'.png', render(n).asPng());
}
const docs = new Map([16,24,32,48,64,128,256,512,1024].map(n => [n, render(n, true).asPng()]));
write(icons, 'song.ico', ico(docs));
write(icons, 'song.icns', icns(docs));
