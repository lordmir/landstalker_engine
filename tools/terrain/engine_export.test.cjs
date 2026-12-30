const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'),vm=require('node:vm');
const lib={};
vm.runInNewContext(['design','engine_export'].map(name=>
    fs.readFileSync(__dirname+'/'+name+'.js','utf8')).join('\n')+'\nthis.newCell=newCell;',lib);
const source='\0'.repeat(64)+'\x05'.repeat(64*256);
test('new recipes finish the rims and separate middle and lower bands',()=>{
    const m=lib.newMap(1,1),c=m.cells[0]=lib.newCell('moss',3);
    for(const [edges,slot,word] of [[1,1,'00AAH'],[8,2,'00AA'],[2,5,'00C7'],[4,6,'00C6']]){
        c.edges=edges;
        assert.equal(lib.patches(m,0,0)[0].words[slot],word);
    }
    const bands=()=>lib.patches(m,0,0).slice(1).map(p=>p.words.join(','));
    const current=bands();
    assert.notEqual(current[1],current[2]);
    assert.notEqual(current[4],current[5]);
    delete m.recipe;
    assert.equal(bands()[1],bands()[2]);
});

test('projected blocks reconstruct the clipped diamond and faces with priority',()=>{
    const m=lib.newMap(1,1),c=m.cells[0]=lib.newCell('moss',3);
    c.type=0xab;
    c.overrides['top:0']={word:'0001P',suggested:'00A8'};
    const {files,sheet}=lib.compileDesign(m,source);
    const rows=path=>files[path+'.csv'].trim().split('\n').map(r=>r.split(','));
    const [[l,t],hm]=rows('rooms/maps/LabDesign/heightmap');
    assert.equal(hm[0],'03ab');
    const blocks=['Primary','Secondary'].flatMap(n=>rows('graphics/blocksets/Lab'+n));
    const pixels=new Map();
    for(const bg of [0,1]){
        const plane=rows('rooms/maps/LabDesign/'+(bg?'background':'foreground'));
        plane.forEach((row,y)=>row.forEach((id,x)=>{
            const a=x+parseInt(l,16)-12,b=y+parseInt(t,16)-12;
            blocks[parseInt(id,16)].forEach((word,i)=>{
                const u=2*(a-b+bg)+i%2,v=a+b+(i>>1);
                const flip=(word.includes('H')?7:0)|(word.includes('V')?56:0);
                sheet[parseInt(word,16)].forEach((color,j)=>{
                    if(color) pixels.set([u,v,j^flip].join(','),color+(word.includes('P')?16:0));
                });
            });
        }));
    }
    assert.equal(pixels.size,256*7);
    assert.ok([...pixels.values()].includes(21));
    for(const {u,v,data} of lib.rasterDesign(m,source).values())
        data.forEach((c,i)=>assert.equal(pixels.get([u,v,i].join(','))??0,c&31));
});
test('rejects geometry above the encodable origin',()=>{
    const m=lib.newMap(1,1);
    m.cells[0]=lib.newCell('moss',15);
    assert.throws(()=>lib.compileDesign(m,source),/origin/);
});

test('a black SW edge exports both native low planes and hides projected walls',()=>{
    const m=lib.newMap(3,3);
    // Rear raised wall ends just under the front lip in screen space.
    m.cells[0]=lib.newCell('moss',3);
    const c=m.cells[4]=lib.newCell('moss',3);
    c.rims=['auto','blue','black','plain'];
    const atlas=source.split('');
    for(let j=0;j<64;j++)atlas[0xb7*64+j]=j%2?'\x0f':'\0';
    const pixels=atlas.join('');
    const grid=lib.rasterDesign(m,pixels);
    const mask=grid.get('0,-3');
    assert.equal(mask.native.bg,'007F');
    assert.equal(mask.native.fg,'00B7H');
    assert.deepEqual([mask.data[0]&15,mask.data[1]&15],[15,5]);
    for(let row=-2;row<4;row++)assert.ok(!grid.get('0,'+row)?.data.some(Boolean));
    const {files}=lib.compileDesign(m,pixels);
    const csv=path=>files[path+'.csv'].trim().split('\n').map(row=>row.split(','));
    const [[l,t]]=csv('rooms/maps/LabDesign/heightmap');
    const blocks=['Primary','Secondary'].flatMap(s=>csv('graphics/blocksets/Lab'+s));
    for(const [plane,x,y,slot,word] of [['background',10,11,0,'007F'],['foreground',10,10,2,'00B7H']]){
        const id=csv('rooms/maps/LabDesign/'+plane)[y-parseInt(t,16)][x-parseInt(l,16)];
        assert.equal(blocks[parseInt(id,16)][slot],word);
    }
    c.rims[3]='blue';
    const capped=lib.rasterDesign(m,pixels);
    assert.equal(capped.get('0,-3').native.fg,'00AE');
    assert.equal(capped.get('0,-2').native.fg,'0077');
    assert.equal(capped.get('1,-1').native.fg,'0097');
    assert.ok(!capped.get('0,0')?.data.some(Boolean));
});
