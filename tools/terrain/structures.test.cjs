const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'), vm=require('node:vm');
const lib={};
vm.runInNewContext(fs.readFileSync(__dirname+'/structures.js','utf8'),lib);

test('vertical strips follow the block diagonal and alternate along a wall',()=>{
    const bg=Array.from({length:7},()=>Array(4).fill(0));
    for(let i=0;i<4;i++) for(let k=0;k<3;k++) bg[i+k][k]=1+i%2+2*k;
    const s=lib.wallRuns({bg})[0];
    assert.equal(s.length,4);
    assert.equal(s.period,2);
    assert.equal(s.pattern.join('/'),'1,3,5/2,4,6');
    bg[5][2]=0;
    assert.equal(lib.wallRuns({bg}).length,0);
});

test('warp source offset, reversed self warp and repeated source',()=>{
    const w={source:{x:15,y:16},destination:{x:12,y:12},direction:'reverse',
             target:'Room038',size:{width:1,height:1},type:0};
    const r={id:38,terrain:[[{word:4,u:9,v:10}]],width:20,rows:20,doors:[],
             warps:[w,w],bgTiles:Array(400).fill('0001'),fgTiles:Array(400).fill('')};
    const a=lib.warpPatterns(r);
    assert.equal(a.length,1);
    assert.equal(a[0].u,6);
    assert.equal(a[0].v,3);
    assert.equal(a[0].fixed,false);
    assert.equal(lib.compareWarps(a[0],a[0]).equal,48);
});

test('count each other map once, honour priority and ignore blank or clipped slots',()=>{
    const a={r:{map:'A'},group:'NW',tiles:[null,['',''],...Array(15).fill(['0001',''])]};
    const b={...a,r:{map:'B'}};
    const c={...b,tiles:b.tiles.slice()};
    c.tiles[4]=['0001P',''];
    assert.equal(lib.compareWarps(a,c).equal,14);
    const matches=lib.warpMatches(a,[a,c,b,{...b,r:{map:'C'},group:'NE'}]);
    assert.equal(matches.length,1);
    assert.equal(matches[0].b,b);
    assert.equal(matches[0].total,15);
});
