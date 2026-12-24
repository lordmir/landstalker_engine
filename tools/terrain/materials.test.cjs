// Run with node --test tools/terrain/materials.test.cjs
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const lib = {};
vm.runInNewContext(fs.readFileSync(__dirname+'/materials.js','utf8'),lib);
const pixels = '\0'.repeat(64)+'\1'.repeat(64)+'\2'.repeat(64);

function fixture() {
    return {width:4, rows:4, fg:[[]], bgTiles:Array(16).fill('0001'),
        fgTiles:Array(16).fill('0002P')};
}

test('all four masks cover exactly 256 pixels',()=>{
    for (const face of ['floor','left','right','art']) {
        const mask=lib.faceMask(face);
        assert.equal([...mask.values()].flat().length,256);
    }
});

test('priority, transparent pixels and cliffs',()=>{
    const sample=lib.materialSampler(pixels);
    const r=fixture();
    const c={u:0,v:0,valid:true,word:0,delta:Array(9).fill(0)};
    assert.equal(JSON.stringify(sample(r,c,'floor')),'[[1,256]]');
    assert.equal(JSON.stringify(sample(r,c,'art')),'[[2,256]]');
    assert.equal(sample(r,c,'left'),null);
    c.delta[7]=-1;
    assert.equal(JSON.stringify(sample(r,c,'left')),'[[2,256]]');
    assert.equal(sample(r,c,'right'),null);
    r.fgTiles.fill('0000H');
    assert.equal(JSON.stringify(sample(r,c,'art')),'[[1,256]]');
});

test('wall classification needs no terrain data and counts reused maps once',()=>{
    function makeRoom(map) {
        const r={...fixture(),map};
        r.cells=lib.artworkCells(r);
        return r;
    }
    const rooms=[makeRoom('A'),makeRoom('A')];
    assert.equal(lib.learnMaterials(rooms,pixels,'art').length,0);
    rooms.push(makeRoom('B'));
    const families=lib.learnMaterials(rooms,pixels,'art');
    assert.equal(families.length,1);
    assert.equal(families[0].maps.size,2);
    assert.equal(families[0].size,6);
    assert.equal(rooms[1].cells[0][0].material.overlap,256);
});
