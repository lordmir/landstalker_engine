const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'),vm=require('node:vm');
const lib={};
vm.runInNewContext(['design','neighbours'].map(n=>fs.readFileSync(__dirname+'/'+n+'.js','utf8')).join('\n')+'\nthis.newCell=newCell;',lib);

test('a one-level step shares two whole tiles between wall and floor',()=>{
    const m=lib.newMap(2,1);
    m.cells=[lib.newCell('moss',3),lib.newCell('moss',2)];
    const lips=()=>[...lib.footprints(m).values()].filter(t=>t.group==='Lip'&&t.full&&t.cells[0][0]!==t.cells[1][0]);
    assert.deepEqual(lips().map(t=>t.simple),['Rtb4/T0','Rtb5/T1']);
    assert.ok(lips().every(t=>!t.locked));
    m.cells[1].overrides['top:0']={word:'0001'};
    assert.deepEqual(lips().map(t=>t.locked),[true,false]);
    m.cells[1].material='ice';
    assert.ok(lips().every(t=>t.locked));
});

test('isolated floor diamonds are partial and cannot suggest full replacements',()=>{
    const m=lib.newMap(1,1);
    m.cells[0]=lib.newCell('moss',0);
    const grid=lib.footprints(m);
    assert.equal(grid.size,8);
    assert.ok([...grid.values()].every(t=>!t.full));
});
