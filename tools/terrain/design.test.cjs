const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'),vm=require('node:vm');
const lib={};
vm.runInNewContext(fs.readFileSync(__dirname+'/design.js','utf8')+'\nthis.newCell=newCell;',lib);

test('the four directions use NE SE SW NW bit order and distinguish walkable drops',()=>{
    const m=lib.newMap(3,3);
    m.cells=m.cells.map(()=>lib.newCell('moss',2));
    assert.equal(lib.geometry(m,1,1).mask,0);
    m.cells[1].flags=4;
    m.cells[5].z=1;
    m.cells[7]=lib.newCell();
    m.cells[3].z=3;
    const g=lib.geometry(m,1,1);
    assert.equal(g.mask,7);
    assert.deepEqual([...g.depths],[2,1]);
    m.cells[4].depth=[0,4];
    m.cells[4].edges=8;
    assert.deepEqual([...lib.geometry(m,1,1).depths],[0,4]);
    assert.equal(lib.patches(m,1,1)[0].auto[0],'00A8');
});

test('a two-level pedestal has a disjoint floor and four 256-pixel bands',()=>{
    const m=lib.newMap(1,1);
    m.cells[0]=lib.newCell('ice',2);
    const used=new Set();
    const ps=lib.patches(m,0,0);
    assert.equal(ps.length,5);
    for(const p of ps){
        let n=0;
        for(let y=p.v*8;y<p.v*8+8*p.words.length/p.cols;y++)
            for(let x=p.u*8;x<(p.u+p.cols)*8;x++) if(lib.containsPixel(p,x,y)){
                assert.ok(!used.has(y*32+x));used.add(y*32+x);n++;
            }
        assert.equal(n,256);
    }
});

test('JSON retains original suggestions, corrections, geometry, flags and notes',()=>{
    const m=lib.newMap(2,1);
    const c=m.cells[0]=lib.newCell('moss',3);
    m.recipe=2; // Preserve the original saved recipe.
    c.flags=6;c.type=5;c.note='Shorten the face';
    c.overrides['left0:0']={suggested:'00C4',word:'00AAHVP'};
    const json=JSON.stringify(lib.feedback(m));
    const saved=JSON.parse(json);
    assert.deepEqual(saved.heightmap,[['6305','4000']]);
    assert.equal(saved.review[0].patches[1].words[0],'00AAHVP');
    assert.equal(saved.review[0].patches[1].auto[0],'00C4');
    assert.equal(JSON.stringify(lib.parseDesign(json,944)),JSON.stringify(m));
    assert.throws(()=>lib.parseDesign(json.replace('00AAHVP','FFFF'),944));
    assert.throws(()=>lib.parseDesign(json.replace('"z":3','"z":16'),944));
});

test('recipe 3 keeps blue notches separate from lower walkable diagonals',()=>{
    const m=lib.newMap(3,3);
    m.recipe=3;
    for(const [i,a,b,wa,wb] of [[0,1,2,'00AAH','00AA'],[2,3,7,'00C7','00AAH'],
        [6,0,4,'00C6','00AA'],[8,5,6,'00C7','00C6']]){
        m.cells=m.cells.map(()=>lib.newCell('moss',3));
        const original=lib.patches(m,1,1)[0].words;
        m.cells[i]=lib.newCell();
        const words=lib.patches(m,1,1)[0].words;
        assert.deepEqual([words[a],words[b]],[wa,wb]);
        m.cells[i]=lib.newCell('moss',2);
        assert.deepEqual(lib.patches(m,1,1)[0].words,original);
        m.cells[i]=lib.newCell();
        m.recipe=2;
        assert.deepEqual(lib.patches(m,1,1)[0].words,original);
        m.recipe=3;
    }
});

test('plain, blue and dark edges share their lip with the face without altering collision',()=>{
    const m=lib.newMap(2,2);
    m.cells[0]=lib.newCell('moss',3);
    m.cells[1]=lib.newCell('moss',2);
    const words=()=>lib.patches(m,0,0);
    const original=lib.feedback(m).heightmap;
    assert.deepEqual([...words()[0].words],['0093','0094','0094H','0093H','00C4','00C5','00A2','00A3']);
    assert.deepEqual([...words().find(p=>p.id==='right0').words.slice(0,2)],['00A2','00A3']);
    m.cells[0].rims=['blue','dark','plain','auto'];
    assert.deepEqual([...words()[0].words.slice(4)],['009D','009E','00A6','00A7']);
    assert.deepEqual(lib.feedback(m).heightmap,original);
    m.cells[0].rims=['invalid'];
    assert.throws(()=>lib.parseDesign(JSON.stringify(m),944));
});

test('reference restoration preserves flags, unedited slots and changed elevations',()=>{
    const m=lib.newMap(1,1);
    m.reference=356;
    const c=m.cells[0]=lib.newCell('moss',1);
    c.overrides['top:1']={word:'00AA',suggested:'0070'};
    const assets={example:[[0x0100]],reference:{rows:1,offset:[11,11],
        planes:{fg:[['006F','0064HP']],bg:[['','0000']]}}};
    assert.equal(lib.restoreFloorEdits(m,assets),1);
    assert.equal(c.overrides['top:1'].word,'0064HP');
    assert.equal(Object.keys(c.overrides).length,1);
    c.z=2;c.overrides['top:1'].word='0001';
    assert.equal(lib.restoreFloorEdits(m,assets),0);
});

test('plain step at a lower diagonal joins both halves of the 73 and 9F tiles',()=>{
    const m=lib.newMap(5,5);
    m.cells=m.cells.map(()=>lib.newCell('moss',3));
    m.cells[3*5+3].z=2;
    const floor=(x,y)=>lib.patches(m,x,y)[0].words;
    assert.equal(floor(2,2)[5],'0073');
    assert.equal(floor(2,3)[3],'0073');
    assert.equal(floor(2,2)[6],'009F');
    assert.equal(floor(3,2)[0],'009F');
    assert.deepEqual([...floor(3,4).slice(2,4)],['0094HP','0093HP']);
    assert.deepEqual([...floor(4,3).slice(0,2)],['0093P','0094P']);
    assert.deepEqual([...floor(3,4).slice(6,8)],['007D','007E']);
    m.cells[3*5+3].z=3;
    assert.deepEqual([...floor(2,2).slice(5,7)],['0080','006F']);
});

test('blue to plain transition joins C6/7E, manual corrections still win',()=>{
    const m=lib.newMap(5,5);
    m.cells=m.cells.map(()=>lib.newCell('moss',3));
    m.cells[3*5+2]=lib.newCell();
    m.cells[1*5+3].z=2;
    const floor=(x,y)=>lib.patches(m,x,y)[0];
    assert.deepEqual([...floor(2,2).words.slice(6)],['00C6','007E']);
    assert.deepEqual([...floor(3,2).words.slice(0,2)],['00C6','007E']);
    m.cells[12].overrides['top:7']={word:'00AA',suggested:'007E'};
    assert.equal(floor(2,2).words[7],'00AA');
    assert.equal(floor(2,2).auto[7],'007E');
});

test('dark SE boundary carries the same 73 across two cells',()=>{
    const m=lib.newMap(3,4);
    m.cells=m.cells.map(()=>lib.newCell('moss',2));
    assert.equal(lib.patches(m,2,1)[0].words[5],'0073');
    assert.equal(lib.patches(m,2,2)[0].words[3],'0073');
});

test('southern doorway lanes suppress both faces after the marker and respect depth overrides',()=>{
    for(const type of [2,3]){
        const m=lib.newMap(5,5);
        const index=(step,lane)=>type===2?5*(1+lane)+1+step:5*(1+step)+1+lane;
        for(let lane=0;lane<2;lane++)for(let step=0;step<3;step++){
            const c=m.cells[index(step,lane)]=lib.newCell('moss',3);
            c.type=[type,0,6][step];
            c.flags=step?2:0;
        }
        const faces=(step,lane)=>{
            const i=index(step,lane);
            return lib.patches(m,i%5,Math.floor(i/5));
        };
        assert.ok(faces(0,1).length>1);
        for(const step of [1,2])for(const lane of [0,1]){
            assert.equal(faces(step,lane).length,1);
            assert.equal(faces(step,lane)[0].threshold,true);
        }
        assert.deepEqual([...faces(2,1)[0].words],type===2?
            ['009F','0070','007F','0073','0093V','0094V','00A6','00A7']:
            ['007D','007E','0091','0073','00A7H','00A6H','00A6','00A7']);
        m.cells[index(2,1)].depth=[1,0];
        assert.equal(faces(2,1).length,2);
        m.cells[index(2,1)].depth=[null,null];
        m.recipe=4;
        assert.ok(faces(2,1).length>1);
        m.recipe=5;
        m.cells[index(2,1)].z=2;
        assert.ok(faces(2,1).length>1);
    }
});

test('isolated type 06 and northern doors do not remove walls',()=>{
    const m=lib.newMap(3,1);
    m.cells=m.cells.map(()=>lib.newCell('moss',2));
    m.cells[0].type=4;m.cells[2].type=6;
    assert.equal(lib.southernDoor(m,2,0),null);
    assert.ok(lib.patches(m,2,0).length>1);
});
