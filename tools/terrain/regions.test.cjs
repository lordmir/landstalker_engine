const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'),vm=require('node:vm');
const lib={};
for (const file of ['edges','structures','regions'])
    vm.runInNewContext(fs.readFileSync(__dirname+'/'+file+'.js','utf8'),lib);

function fixture() {
    const r={id:1,width:8,rows:8,fgTiles:Array(64).fill(''),bgTiles:Array(64).fill(''),
             entrances:[],doors:[]};
    r.terrain=[0,1].map(y=>[0,1].map(x=>{
        const z=x+y===0?1:0;
        return {x,y,z,word:z?0x100:0x4000,u:2+2*(x-y),v:3+x+y-2*z};
    }));
    return r;
}
const pixels='\0'.repeat(64)+'\x01'.repeat(64);

test('a raised cell contributes two visible faces and two blocked sides',()=>{
    const r=fixture();
    r.bgTiles[0]='0001';
    r.fgTiles[3*8+3]='0001H';
    const g=lib.terrainRegions(r,pixels);
    assert.equal(g.faces.length,2);
    assert.equal(g.blocked.length,2);
    assert.equal(g.predictedPixels,512);
    assert.equal(g.mask[0],4);
    assert.equal(g.mask[16*64+31],1);
    assert.equal(g.painted[24*64+31],2);
    assert.equal(g.mask[24*64+32],3);
    assert.equal(g.painted[24*64+32],0);
});

test('nearer surface covers the projected face behind it',()=>{
    const r=fixture();
    Object.assign(r.terrain[1][1],{word:0x100,z:1,v:3});
    const g=lib.terrainRegions(r,pixels);
    assert.equal(g.mask[39*64+31],1);
    assert.equal(g.mask[39*64+32],1);
});

test('two-cell stair source preserves both heightmap positions',()=>{
    const r=fixture();
    r.terrain[0][0].word=0x105;
    r.warps=[{source:{x:12,y:12},target:'Room359',size:{width:2,height:1},type:1}];
    r.entrances=lib.warpPatterns(r);
    const [w]=lib.terrainRegions(r,pixels).warps;
    assert.equal(w.kind,'Stairs');
    assert.equal(w.cells.length,2);
    assert.equal(w.cells[1].cx,48);
    assert.equal(w.cells[1].cy,40);
});
