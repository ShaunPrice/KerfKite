/* Pack the web editor's template catalogue for the native desktop editor: native/desktop/artwork/data/templates.bin.
   Run it after the artwork in studio/static has changed. The form of the file is told in
   native/desktop/artwork/core/templates.hpp; tests/js/desktop-artwork.test.cjs holds it against the web editor's. */
const fs = require('node:fs'), path = require('node:path');
const {deflateSync} = require('node:zlib');
const root = path.resolve(__dirname, '..');
const {catalogEntries} = require(path.join(root, 'studio/static/templates.js'));

const STEPS = 10000;  // in a unit of the template's 0 to 100
const groups = new Map(), list = [];
for (const [key, template] of catalogEntries()) {
    if (!groups.has(key)) groups.set(key, []);
    const members = groups.get(key);
    list.push([groups.size - 1, template.id, template.name, template.category, template.aspect]);
    if (members !== [...groups.values()].at(-1)) throw new Error('The templates of a recipe must follow one another: ' + template.id);
    members.push(template.paths);
}

function pack(members) {
    const bytes = [];
    const put = value => {
        for (; value >= 128; value = Math.floor(value / 128)) bytes.push(value % 128 + 128);
        bytes.push(value);
    };
    for (const paths of members) {
        put(paths.length);
        for (const line of paths) put(line.length);
    }
    for (const axis of [0, 1]) for (const paths of members) for (const line of paths) {
        let place = 0, step = 0;
        for (const point of line) {
            const next = Math.round(point[axis] * STEPS), change = next - place - step;
            put(change < 0 ? -2 * change - 1 : 2 * change);
            step = next - place;
            place = next;
        }
    }
    return Buffer.from(bytes);
}

const packed = [...groups.values()].map(pack).map(bytes => ({bytes: deflateSync(bytes, {level: 9}), length: bytes.length}));
const table = Buffer.from(JSON.stringify([packed.map(({bytes, length}) => [bytes.length, length]), list]));
const head = deflateSync(table, {level: 9}), size = Buffer.alloc(4);
size.writeUInt32LE(head.length);
const file = path.join(root, 'native/desktop/artwork/data/templates.bin');
fs.mkdirSync(path.dirname(file), {recursive: true});
fs.writeFileSync(file, Buffer.concat([Buffer.from('KKTMPL1\n', 'latin1'), size, head, ...packed.map(({bytes}) => bytes)]));
console.log(`${list.length} templates in ${groups.size} groups, ${fs.statSync(file).size} bytes`);
