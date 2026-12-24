const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'),vm=require('node:vm');
const rules=require('./wall_rules.json');
const lib={};
vm.runInNewContext(['design','generate_walls'].map(n=>fs.readFileSync(__dirname+'/'+n+'.js','utf8')).join('\n')+
    '\nthis.newCell=newCell;',lib);

test('every generated join is supported and stacked bands share their two words',()=>{
    for(const side of ['left','right'])for(let depth=1;depth<=15;depth++){
        for(const random of [()=>0,()=>0.5,()=>0.999999]){
            let prior=null;
            for(let i=0;i<8;i++){
                const col=lib.wallColumn(rules,side,depth,prior,random);
                assert.equal(col.length,depth);
                col.forEach((p,k)=>{
                    const role=depth===1?'Single':k===0?'Top':k===depth-1?'Bottom':'Middle';
                    const group=rules[side+role];
                    assert.ok(group.includes(p));
                    if(prior)assert.ok(prior[k].next[group.indexOf(p)]>=2);
                    if(k)assert.deepEqual(col[k-1].words.slice(4),p.words.slice(0,2));
                });
                prior=col;
            }
        }
    }
});

test('seeded generation preserves hand-edited runs, survives JSON, and clears cleanly',()=>{
    const m=lib.newMap(8,1);
    m.cells=m.cells.map(()=>lib.newCell('moss',3));
    for(const c of m.cells)c.rims=['auto','blue','blue','auto'];
    m.cells[2].overrides['left1:0']={word:'00A0',suggested:'006A'};
    const before=JSON.stringify(m);
    assert.equal(lib.generateWalls(m,rules,356).skipped,8);
    assert.ok(m.cells.every(c=>!Object.keys(c.overrides).some(k=>k.startsWith('left')&&c.overrides[k].generated)));
    assert.ok(m.cells.some(c=>Object.values(c.overrides).some(v=>v.generated)));
    const text=JSON.stringify(lib.feedback(m));
    const loaded=lib.parseDesign(text,944);
    lib.generateWalls(loaded,rules,356);
    assert.equal(JSON.stringify(lib.feedback(loaded)),text);
    lib.clearWalls(loaded);
    assert.equal(JSON.stringify(loaded),before);
});

test('repeated generation varies compatible runs and ignores non-Moss cells',()=>{
    const m=lib.newMap(12,1);
    m.cells=m.cells.map(()=>lib.newCell('moss',2));
    for(const c of m.cells)c.rims=['auto','blue','blue','auto'];
    m.cells[0]=lib.newCell('ice',2);
    const seen=new Set();
    for(let seed=1;seed<=20;seed++){
        lib.generateWalls(m,rules,seed);
        seen.add(JSON.stringify(m.cells));
        assert.equal(Object.keys(m.cells[0].overrides).length,0);
    }
    assert.ok(seen.size>1);
});
