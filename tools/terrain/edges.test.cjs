const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'), vm=require('node:vm');
const lib={};
vm.runInNewContext(fs.readFileSync(__dirname+'/edges.js','utf8'),lib);

function fixture(mask) {
    // A level 0 vertex at (8,12) projects to (8,8) at level 2.
    const cell=i=>({u:6,v:10-(mask&1?4:0),z:mask&(1<<i)?2:0,word:0});
    return {width:16,rows:16,terrain:[[cell(0),cell(1)],[cell(3),cell(2)]]};
}

test('all twelve oriented steps use the upper plane',()=>{
    for (const [kind,masks] of Object.entries({Convex:[1,2,4,8],Straight:[3,6,9,12],Concave:[14,13,11,7]})) {
        for (const mask of masks) {
            const [p]=lib.terrainVertices(fixture(mask));
            assert.deepEqual([p.kind,p.mask,p.u,p.v,p.drop],[kind,mask,6,6,2]);
        }
    }
    assert.equal(lib.terrainVertices(fixture(2))[0].direction,'right');
    assert.equal(lib.terrainVertices(fixture(7))[0].direction,'left');
});

test('exclude flat, saddle, multi-level, blocked and clipped vertices',()=>{
    for (const mask of [0,5,10,15]) assert.equal(lib.terrainVertices(fixture(mask)).length,0);
    const r=fixture(1);
    r.terrain[1][1].z=1;
    assert.equal(lib.terrainVertices(r).length,0);
    r.terrain[1][1].z=0;
    r.terrain[0][0].word=0x4000;
    assert.equal(lib.terrainVertices(r).length,0);
    r.terrain[0][0].word=0;
    r.width=9;
    assert.equal(lib.terrainVertices(r).length,0);
});

test('transparent tiles, flips and priority remain distinct',()=>{
    const blank=lib.transparentTiles('\0'.repeat(64)+'x'.repeat(64));
    const r={width:4,fgTiles:Array(16).fill('0000H'),bgTiles:Array(16).fill('0001')};
    r.fgTiles[1]='0001HP';
    r.fgTiles[2]='0001V';
    const words=l=>lib.vertexWords(r,{u:0,v:0},l,blank);
    assert.deepEqual([...words('low').slice(0,3)],['','','0001V']);
    assert.equal(words('high')[1],'0001HP');
    assert.equal(words('bg')[1],'0001');
});

test('one map cannot outvote two others by repeating a tile',()=>{
    const patch=w=>Array(16).fill(w);
    const [v]=lib.vertexAgreement([Array(20).fill(patch('A')),[patch('B')],[patch('B')],[patch('')]]);
    assert.equal(v.word,'B');
    assert.equal(v.share,.5);
    assert.equal(lib.vertexAgreement([])[0].share,0);
});

test('impassable lower cells are blocked, ordinary steps have a lip on each side',()=>{
    const terrain=[[{word:0x4000,z:0},{word:0,z:2},{word:0,z:1},{word:0,z:1}]];
    terrain[0].forEach((c,x)=>Object.assign(c,{x,y:0,u:2*x,v:x}));
    const sides=lib.terrainSides({terrain});
    assert.deepEqual([...sides.filter(s=>s.kind!=='outside').map(s=>s.kind)],['drop','blocked','flat','rise','flat']);
});

test('vertical offsets point inside both halves, and clipped pixels are unknown',()=>{
    for (const sy of [1,-1]) {
        const read=(x,y)=>y===16+(sy===1?3:-4)-sy*(x>>1)?8:0;
        const profile=lib.sideProfile({sx:1,sy,cx:0,cy:16},read,new Set([8]));
        const stats=lib.boundaryStats([{profile}]);
        assert.deepEqual([stats.hits,stats.shift,stats.peak],[0,4,16]);
    }
    const r={width:1,rows:1,fgTiles:['0001H'],bgTiles:['0002']};
    const read=lib.roomPixelReader(r,'\0'.repeat(71)+'\x08'+'\0'.repeat(56)+'\x0b'.repeat(64));
    assert.deepEqual([read(0,0),read(1,0),read(8,0)],[8,11,null]);
});
