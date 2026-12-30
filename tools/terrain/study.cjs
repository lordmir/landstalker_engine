// Run via study_tiles.py. Only project sources are executed.
const fs=require('node:fs'),vm=require('node:vm');
vm.runInThisContext(['design','engine_export','neighbours'].map(n=>
    fs.readFileSync(__dirname+'/'+n+'.js','utf8')).join('\n'));
const {rooms,pixels,design}=JSON.parse(fs.readFileSync(0,'utf8'));
const source=atob(pixels),count=source.length/64;
const words=new Map(),patterns=new Map();
for(let i=0;i<count;i++) for(const [flip,suffix] of [[0,''],[7,'H'],[56,'V'],[63,'HV']]){
    const w=tileWord(i.toString(16)+suffix);
    const pattern=Array.from({length:64},(_,j)=>source.charCodeAt(i*64+(j^flip))).map(c=>c.toString(16)).join('');
    words.set(w,pattern);
    if(!patterns.has(pattern)) patterns.set(pattern,w);
}
const empty=words.get('0000');
function composite(bg,fg){
    if(bg.endsWith('P')&&!fg.endsWith('P')) [bg,fg]=[fg,bg];
    const a=words.get(bg.replace(/P$/,''))||empty,b=words.get(fg.replace(/P$/,''))||empty;
    return Array.from(b,(c,i)=>c==='0'?a[i]:c).join('');
}
function visible(bg,fg){return patterns.get(composite(bg,fg))||"mixed";}
function model(r){
    const m=newMap(r.height[0].length,r.height.length);
    m.recipe=4; // Keep the historical wall sample population stable.
    m.cells=r.height.flat().map(w=>({...newCell(w===0x4000?'void':'moss',(w>>8)&15),flags:w>>12,type:w&255}));
    return m;
}
function samples(r){
    const m=model(r);
    const [left,top]=r.offset,result=[];
    for(const t of footprints(m).values()){
        if(!t.full) continue;
        const u=t.u+2*(r.rows-1-left+top),v=t.v+24-left-top;
        const bg=r.planes.bg[v]?.[u],fg=r.planes.fg[v]?.[u];
        if(bg===undefined) continue;
        result.push({...t,word:visible(bg,fg)});
    }
    return result;
}
// Each map contributes one vote per signature, split between its variants.
function train(maps,field){
    const table=new Map();
    for(const {id,tiles} of maps){
        const local=new Map();
        for(const t of tiles){
            const key=t[field];
            if(!local.has(key)) local.set(key,new Map());
            const hist=local.get(key);
            hist.set(t.word,(hist.get(t.word)||0)+1);
        }
        for(const [key,hist] of local){
            if(!table.has(key)) table.set(key,new Map());
            const total=[...hist.values()].reduce((a,b)=>a+b);
            table.get(key).set(id,[...hist].map(([w,n])=>[w,n/total]));
        }
    }
    return table;
}
function predict(entries,exclude){
    const votes=new Map();
    let n=0;
    for(const [id,hist] of entries||[]) if(id!==exclude){
        n++;
        for(const [w,f] of hist) votes.set(w,(votes.get(w)||0)+f);
    }
    const [word,score]=[...votes].sort((a,b)=>b[1]-a[1])[0]||['',0];
    const share=n?score/n:0;
    return {word,n,share,accept:n>=3&&share>=.75&&!['mixed','0000'].includes(word)};
}
const maps=rooms.map(r=>({id:r.id,tiles:samples(r)}));
const moss=maps.filter(m=>{const floor=m.tiles.filter(t=>t.group==="Floor");return floor.filter(t=>["006F","0070","007F","0080"].includes(t.word)).length>floor.length/2;});
if(!design){
    const extract=require("./wall_samples.cjs");
    const bands=rooms.filter(r=>moss.some(m=>m.id===r.id)).flatMap(r=>extract(r,model(r),composite));
    process.stdout.write(JSON.stringify({bands,moss:moss.length,words:Object.fromEntries(words)}));
} else {
const stats=[];
for(const field of ["simple","detail","local"]){
    const table=train(moss,field);
    for(const map of moss){
        const cache=new Map();
        for(const t of map.tiles){
            const key=t[field];
            if(!cache.has(key)) cache.set(key,predict(table.get(key),map.id));
            const p=cache.get(key);
            for(const set of ['All',...(map.id===356?['356']:[])]){
                let row=stats.find(s=>s.field===field&&s.group===t.group&&s.set===set);
                if(!row) stats.push(row={field,group:t.group,set,total:0,hit:0,accepted:0,correct:0});
                row.total++;
                const hit=p.word===t.word&&!['mixed','0000'].includes(t.word);
                if(hit) row.hit++;
                if(p.accept){row.accepted++;if(hit) row.correct++;}
            }
        }
    }
}
const m=parseDesign(JSON.stringify(design),count,rooms.find(r=>r.id===356).height);
const table=train(moss,"detail"),grid=footprints(m),tiles=[];
for(const [key,{u,v,data}] of rasterDesign(m,source)){
    const t=grid.get(key),p=predict(table.get(t.detail));
    const raw=Array.from(data,c=>c&15);
    if(!raw.some(Boolean)) continue;
    const original=patterns.get(raw.map(c=>c.toString(16)).join(''))||'mixed';
    const candidate=t.full&&!t.locked&&p.n>=3&&words.has(p.word)&&p.word!=="0000"&&original==="mixed"&&data.every(c=>!(c&16));
    const change=candidate&&p.accept;
    tiles.push({...t,...p,raw,original,change,candidate,after:candidate?Array.from(words.get(p.word),c=>parseInt(c,16)):raw});
}
console.log(JSON.stringify({stats,tiles,maps:maps.length,moss:moss.length}));
}
