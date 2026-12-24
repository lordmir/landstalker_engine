const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'),vm=require('node:vm');
const b={atob};
vm.runInNewContext(['design','overlap','engine_export','blocks'].map(n=>
    fs.readFileSync(__dirname+'/'+n+'.js','utf8')).join('\n')+'\nthis.newCell=newCell;',b);

const fixture={
    fg:[[0,1],[0,0]],bg:[[2,0],[0,0]],offset:[5,6],height:[[0x0200]],split:2,png:'',
    blocks:[['0000','0000','0000','0000'],['0001H','0001','0001','0001P'],['0002','0002','0002','0002']]
};
test('block hit testing inverts negative screen coordinates and the staggered layers',()=>{
    for(const l of ['bg','fg'])for(const x of [0,11,20])for(const y of [0,8,23]){
        const [u,v]=b.blockOrigin(x,y,l);
        for(const d of [0,7,8,15.9])assert.deepEqual([...b.blockAtPixel(u+d,v+d,l)],[x,y]);
    }
    assert.deepEqual([...b.blockOrigin(12,12,'fg')],[-16,-8]);
    assert.deepEqual([...b.blockOrigin(12,12,'bg')],[0,-8]);
});
test('a zero edit erases only its layer and survives a JSON round trip',()=>{
    const m=b.newMap(1,1);
    m.reference=356;m.cells[0]=b.newCell('moss',2);
    const p=b.newBlockProject(m,'original'),base=b.originalPlanes(fixture);
    const files=b.blockFiles(p,base,fixture);
    assert.equal(files['rooms/maps/LabDesign/heightmap.csv'],'05,06\n0200\n');
    assert.equal(files['rooms/maps/LabDesign/foreground.csv'],'0000,0001\n0000,0000\n');
    assert.equal(files['graphics/blocksets/LabSecondary.csv'],'0002,0002,0002,0002\n');
    p.edits.fg['6,6']=0;p.edits.bg['6,6']=1;
    const loaded=b.parseBlocks(JSON.stringify(p),fixture,944);
    const grids=b.resolveBlocks(base,loaded.edits);
    assert.equal(grids.fg['6,6'],undefined);
    assert.equal(grids.bg['6,6'],1);
    assert.equal(base.fg['6,6'],1);
    p.edits.fg['6,6']=fixture.blocks.length;
    assert.throws(()=>b.parseBlocks(JSON.stringify(p),fixture,944),/Invalid block/);
});
test('terrain imports use only native blocks and honour priority and flip bits',()=>{
    const src='\0'.repeat(64)+'\x01'+'\x02'.repeat(63)+'\x03'.repeat(64*256);
    const lib=b.blockLibrary(fixture,src),m=b.newMap(2,2);
    assert.equal(lib.pixels[lib.blocks[1][0]][7],1);
    assert.equal(lib.pixels[lib.blocks[1][3]][0],17);
    m.cells=m.cells.map(()=>b.newCell('moss',1));
    const p=b.parseBlocks(JSON.stringify(m),fixture,257);
    assert.equal(p.base,'generated');
    const grids=b.matchBlocks(p.terrain,src,lib),ids=[...Object.values(grids.bg),...Object.values(grids.fg)];
    assert.ok(ids.length&&ids.every(id=>id>0&&id<fixture.blocks.length));
    assert.deepEqual(grids,b.matchBlocks(p.terrain,src,lib));
    grids.bg['110,111']=1;
    assert.throws(()=>b.blockFiles(p,grids,fixture),/64/);
});

test('cell block edits share placements, follow elevation and survive JSON review',()=>{
    const m=b.newMap(3,3),base={fg:{},bg:{}};
    m.cells=m.cells.map(()=>b.newCell('moss',2));
    const floor=x=>b.faceBlocks(m,x,0,b.patches(m,x,0,null)[0],'fg');
    assert.equal(floor(0).length,3);
    const shared=floor(0).find(a=>floor(1).some(c=>c.key===a.key));
    b.setFaceBlock(m,b.projectBlockEdits(m,base),0,0,shared,42,7);
    const saved=b.feedback(m);
    assert.equal(saved.review[0].blockEdits[0].id,42);
    const copy=b.parseDesign(JSON.stringify(saved),936);
    assert.equal(b.projectBlockEdits(copy,base).planes.fg[shared.key],42);
    m.cells[0].z++;
    const moved=floor(0)[shared.slot];
    assert.notEqual(shared.key,moved.key);
    assert.equal(b.projectBlockEdits(m,base).planes.fg[moved.key],42);
    m.cells[0].z--;
    b.setFaceBlock(m,b.projectBlockEdits(m,base),1,0,floor(1).find(c=>c.key===shared.key),null,0);
    assert.equal(m.blockEdits,undefined);
});
