const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'),vm=require('node:vm');
const lib={};
vm.runInNewContext(['design','overlap'].map(file=>fs.readFileSync(__dirname+'/'+file+'.js','utf8')).join('\n')+
    '\nthis.newCell=newCell;',lib);

test('partial sight lines do not mark a whole foreground block',()=>{
    const m=lib.newMap(3,3);
    m.cells[0]=lib.newCell('moss',1);
    m.cells[5]=lib.newCell('moss',2);
    const {cells,tiles}=lib.findOverlaps(m);
    const c=cells.get(0);
    assert.equal(c.points[8*16+8],0);
    assert.equal(c.points[8*16+9],1);
    assert.equal(c.count,c.points.reduce((n,v)=>n+v,0));
    assert.equal(tiles.size,0);
    m.cells[5].z=1;
    assert.equal(lib.findOverlaps(m).cells.size,0);
});

test('blocked high terrain can hide a lower player but is not a path',()=>{
    const m=lib.newMap(2,1);
    m.cells[0]=lib.newCell('moss',1);
    m.cells[1]=lib.newCell('moss',3);
    m.cells[1].flags=4;
    const {cells,tiles}=lib.findOverlaps(m);
    assert.equal(cells.has(1),false);
    assert.ok(cells.get(0).points[136]);
    assert.equal(tiles.size,10);
    assert.ok(tiles.has('2,-5'));
    assert.ok(tiles.has('3,-1'));
    m.cells[0].flags=4;
    assert.equal(lib.findOverlaps(m).cells.size,0);
});

test('room 356 lower routes match engine counts and original priority regions',()=>{
    const m=lib.newMap(32,16);
    // Walkable height bands only. No reference tiles or priority flags.
    function rect(x,y,w,h,z){
        for(let j=y;j<y+h;j++)for(let i=x;i<x+w;i++)m.cells[i+32*j]=lib.newCell('moss',z);
    }
    rect(23,6,2,3,2);rect(25,7,7,2,2);
    rect(13,6,6,5,3);rect(14,9,2,1,2);
    rect(19,12,4,2,3);rect(23,12,4,2,5);rect(25,14,2,2,5);
    const before=JSON.stringify(m);
    const {cells,tiles}=lib.findOverlaps(m);
    assert.equal(JSON.stringify(m),before);
    const counts=[...cells].map(([i,c])=>[i%32,i>>5,c.count]);
    assert.deepEqual(counts,[[23,8,112],[24,8,84],[14,9,256],[15,9,256],[20,12,84],
        [21,12,256],[22,12,256],[21,13,119],[22,13,256]]);
    const expected=new Set();
    for(const [u,v,w,h] of [[10,18,2,3],[12,19,4,3],[20,26,2,5],[22,25,2,5]])
        for(let j=0;j<h;j++)for(let i=0;i<w;i++)expected.add([u+i,v+j].join(','));
    assert.deepEqual(new Set(tiles.keys()),expected);
});

test('auto priority follows height changes, preserves hand edits and survives JSON',()=>{
    const m=lib.newMap(2,1);
    m.cells[0]=lib.newCell('moss',1);
    m.cells[1]=lib.newCell('moss',3);
    m.autoPriority=true;
    const top=()=>lib.patches(m,0,0)[0];
    assert.ok(top().words[2].endsWith('P'));
    assert.ok(!top().words[0].endsWith('P'));
    const word=top().words[2].replace(/P$/,'');
    m.cells[0].overrides['top:2']={word,suggested:word+'P'};
    m.cells[0].overrides['top:0']={word:'00AAP',suggested:'00AA'};
    assert.equal(top().words[2],word);
    assert.equal(top().words[0],'00AAP');
    assert.equal(lib.parseDesign(JSON.stringify(lib.feedback(m)),944).autoPriority,true);
    m.cells[1].z=1;
    assert.ok(!top().words[3].endsWith('P'));
    assert.equal(top().words[0],'00AAP');
    m.autoPriority='yes';
    assert.throws(()=>lib.parseDesign(JSON.stringify(m),944));
});

test('auto priority is reversible and respects shared positions and low background pairs',()=>{
    const m=lib.newMap(2,2);
    m.cells=m.cells.map(()=>lib.newCell('moss',1));
    m.cells[3].z=3;
    const first=lib.patches(m,0,0)[0].words;
    m.autoPriority=true;
    const a=lib.patches(m,0,0)[0],b=lib.patches(m,1,0)[0];
    assert.ok(a.words[6].endsWith('P')&&b.words[0].endsWith('P'));
    m.cells[0].edges=4;
    m.cells[0].rims=['auto','auto','black','auto'];
    const ps=lib.patches(m,0,0);
    assert.equal(ps[0].words[4],'007F');
    assert.equal(ps[1].words[0],'00B7HP');
    m.cells[0].edges=null;
    delete m.cells[0].rims;
    m.autoPriority=false;
    assert.deepEqual(lib.patches(m,0,0)[0].words,first);
});
