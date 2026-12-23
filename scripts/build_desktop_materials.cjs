// Writes the web editor's materials catalogue (studio/static/materials-data.js) as JSON inside a C++ file for the
// desktop editor: node scripts/build_desktop_materials.cjs. tests/js/desktop-machining.test.cjs fails when the two differ.
'use strict';
const fs=require('fs'),path=require('path');
const root=path.join(__dirname,'..'),{tools,materials,sources}=require(path.join(root,'studio','static','materials-data.js'));
const LIMIT=100;  // characters of a line; MSVC takes literals up to 16 KB, so they are joined when the program first asks
const json=JSON.stringify({tools,materials,sources}).replace(/[^\x20-\x7e]/g,c=>'\\u'+c.charCodeAt(0).toString(16).padStart(4,'0'));
const lines=[];
for(let i=0;i<json.length;i+=LIMIT)lines.push('    '+JSON.stringify(json.slice(i,i+LIMIT))+',');
fs.writeFileSync(path.join(root,'native','desktop','machining','core','materials_data.cpp'),
`// Made by scripts/build_desktop_materials.cjs from studio/static/materials-data.js. Change that file, not this one.
// clang-format off
namespace kerfkite {
namespace desktop {
namespace machining {

extern const char *const MATERIALS_JSON[];
const char *const MATERIALS_JSON[] = {
${lines.join('\n')}
    nullptr,
};

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
`);
