// Coordinates are absolute map cells (heightmap origin 12,12). A BG block
// shares its screen columns with the two vertically adjacent FG blocks.
const blockHex=n=>n.toString(16).padStart(4,'0').toUpperCase();
const blockKey=(x,y)=>x+','+y;
const blockPlanes=['bg','fg'];
function blockOrigin(x,y,layer){
    return [16*(x-y+(layer==='bg'?1:0))-16,8*(x+y-24)-8];
}
function blockAtPixel(px,py,layer){
    const d=Math.floor((px+16)/16)-(layer==='bg'?1:0);
    const y=Math.floor(((py+8)/8-d)/2)+12;
    return [y+d,y];
}
function originalPlanes(a){
    const out={fg:{},bg:{}};
    for(const l of blockPlanes)a[l].forEach((row,j)=>row.forEach((id,i)=>{
        if(id)out[l][blockKey(i+a.offset[0],j+a.offset[1])]=id;
    }));
    return out;
}
function newBlockProject(terrain,base='generated'){
    return {format:'labyrinth-blocks-v1',base,terrain,edits:{fg:{},bg:{}}};
}
function parseBlocks(text,a,count){
    const p=JSON.parse(text);
    if(p?.format==='labyrinth-design-v1')
        return newBlockProject(parseDesign(text,count,a.height));
    if(p?.format!=='labyrinth-blocks-v1'||!['original','generated'].includes(p.base))
        throw Error('Open a Labyrinth block project or terrain design JSON.');
    p.terrain=parseDesign(JSON.stringify(p.terrain),count,a.height);
    if(p.base==='original'&&p.terrain.reference!==356)throw Error('Room 356 geometry required.');
    for(const l of blockPlanes){
        const edits=p.edits?.[l];
        if(!edits||typeof edits!=='object'||Array.isArray(edits))throw Error('Missing block plane.');
        for(const [key,id] of Object.entries(edits)){
            const xy=key.split(',').map(Number);
            if(xy.length!==2||xy.join(',')!==key||!xy.every(v=>Number.isInteger(v)&&v>=0&&v<=126)||
               !Number.isInteger(id)||id<0||id>=a.blocks.length)throw Error('Invalid block placement.');
        }
    }
    return p;
}
function resolveBlocks(base,edits){
    const result={};
    for(const layer of blockPlanes){
        const grid=result[layer]={...base[layer]};
        for(const [k,id] of Object.entries(edits[layer])){
            if(id)grid[k]=id;else delete grid[k];
        }
    }
    return result;
}

// Convert native H/V/P words into indexed tile pixels, keeping P in bit 4.
function blockLibrary(a,source){
    const words=['0000'],pixels=[new Uint8Array(64)],ids=new Map([['0000',0]]);
    const blocks=a.blocks.map((row,id)=>row.map(raw=>{
        const w=id?raw.toUpperCase():'0000';
        if(!ids.has(w)){
            const flip=(w.includes('H')?7:0)|(w.includes('V')?56:0),start=parseInt(w,16)*64;
            const colors=Uint8Array.from({length:64},(_,i)=>{
                const c=source.charCodeAt(start+(i^flip));
                return c&&w.includes('P')?c|16:c;
            });
            ids.set(w,words.length);words.push(w);pixels.push(colors);
        }
        return ids.get(w);
    }));
    const usage=blocks.map(()=>0);
    for(const l of blockPlanes)for(const row of a[l])for(const id of row)if(id)usage[id]++;
    const order=blocks.map((_,i)=>i).sort((i,j)=>usage[j]-usage[i]||i-j);
    return {blocks,pixels,words,order,usage};
}

// Fit whole existing blocks, never individual tile IDs. Each pass holds
// one plane fixed and scores the visible composite on the other plane.
function matchBlocks(m,source,lib){
    const target=rasterDesign(m,source),planes={bg:{},fg:{}};
    const coords={bg:new Map(),fg:new Map()},samples=new Map(),blank=new Uint8Array(64);
    for(const [key,t] of target){
        if(!t.data.some(Boolean))continue;
        const colors=t.data.map(c=>c&31);
        samples.set(key,colors);
        for(const layer of blockPlanes){
            const [x,y]=blockAtPixel(t.u*8-16,t.v*8-8,layer);

            const [px,py]=blockOrigin(x,y,layer);
            const u=(px+16)/8,v=(py+8)/8;
            coords[layer].set(blockKey(x,y),[u,v]);
        }
    }
    const drawn={bg:new Map(),fg:new Map()},cache=new Map();
    function loss(c,goal){
        if(c===goal)return 0;
        if(!c||!goal)return 10;
        return ((c^goal)&16?8:0)+((c^goal)&15?3:0);
    }
    function costs(key,layer){
        const want=samples.get(key)||blank;
        const fixed=drawn[layer==='fg'?'bg':'fg'].get(key)||0;
        const pair=target.get(key)?.native;
        const preferred=pair?.[layer]?.toUpperCase();
        const signature=layer+fixed+':'+(preferred||'')+':'+String.fromCharCode(...want);
        if(cache.has(signature))return cache.get(signature);
        const other=lib.pixels[fixed],scores=new Uint16Array(lib.pixels.length);
        const fg=layer==='fg';
        for(let j=0;j<scores.length;j++){
            let cost=0;
            const tile=lib.pixels[j];
            for(let i=0;i<64;i++){
                const bg=fg?other[i]:tile[i],front=fg?tile[i]:other[i];
                const c=!front||((bg&16)&&!(front&16))?bg:front;
                const goal=want[i];
                cost+=loss(c,goal);
                if(!fg&&(tile[i]&16))cost+=6;
            }
            scores[j]=cost+(preferred&&lib.words[j]!==preferred?200:0);
        }
        if(cache.size>2048)cache.clear();
        cache.set(signature,scores);
        return scores;
    }
    function fit(layer){
        for(const [pos,[u,v]] of coords[layer]){
            const keys=[u+','+v,(u+1)+','+v,u+','+(v+1),(u+1)+','+(v+1)];
            const [a,b,c,d]=keys.map(k=>costs(k,layer));
            let best=0,score=a[0]+b[0]+c[0]+d[0];
            for(const id of lib.order){
                const row=lib.blocks[id];
                const n=a[row[0]]+b[row[1]]+c[row[2]]+d[row[3]];
                if(n<score){score=n;best=id;if(!score)break;}
            }
            if(best)planes[layer][pos]=best;else delete planes[layer][pos];
            keys.forEach((k,i)=>drawn[layer].set(k,lib.blocks[best][i]));
        }
    }
    // There is no horizontal overlap between screen columns. Compare
    // foreground-first and background-first fits separately in each strip.
    const winners=new Map(),output={bg:{},fg:{}};
    for(const order of [['fg','bg'],['bg','fg']]){
        for(const l of blockPlanes){drawn[l].clear();planes[l]={};}
        for(let i=0;i<2;i++)for(const l of order)fit(l);
        const scores=new Map();
        for(const key of new Set([...drawn.bg.keys(),...drawn.fg.keys()])){
            const col=Math.floor(Number(key.split(',')[0])/2);
            const want=samples.get(key)||blank;
            const front=drawn.fg.get(key)||0,back=drawn.bg.get(key)||0;
            let score=0;
            for(let i=0;i<64;i++){
                const f=lib.pixels[front][i],b=lib.pixels[back][i];
                score+=loss(!f||((b&16)&&!(f&16))?b:f,want[i]);
                if(b&16)score+=6;
            }
            const pair=target.get(key)?.native;
            if(pair?.bg&&pair.bg.toUpperCase()!==lib.words[back])score+=200;
            if(pair?.fg&&pair.fg.toUpperCase()!==lib.words[front])score+=200;
            scores.set(col,(scores.get(col)||0)+score);
        }
        const replace=new Set();
        for(const [col,score] of scores)if(!winners.has(col)||winners.get(col)>score){
            replace.add(col);winners.set(col,score);
        }
        for(const l of blockPlanes)for(const [key,[u]] of coords[l]){
            if(!replace.has(u/2))continue;
            if(planes[l][key])output[l][key]=planes[l][key];
            else delete output[l][key];
        }
    }
    return output;
}

function similarBlocks(lib,id){
    const source=lib.blocks[id];
    return lib.blocks.map((row,index)=>{
        let cost=0;
        for(let j=0;j<4;j++){
            const a=lib.pixels[source[j]],b=lib.pixels[row[j]];
            for(let i=0;i<64;i++){
                if(a[i]!==b[i])cost+=!a[i]||!b[i]?10:((a[i]^b[i])&16)?4:1;
            }
        }
        return {index,cost};
    }).sort((a,b)=>a.cost-b.cost||lib.usage[b.index]-lib.usage[a.index]).slice(0,36).map(p=>p.index);
}

function blockFiles(project,planes,a){
    const m=project.terrain,original=project.base==='original';
    let left=original?a.offset[0]:63,top=original?a.offset[1]:63;
    let right=original?left+a.fg[0].length-1:0,bottom=original?top+a.fg.length-1:0;
    for(const l of blockPlanes)for(const key of Object.keys(planes[l])){
        const [x,y]=key.split(',').map(Number);
        left=Math.min(x,left);top=Math.min(y,top);right=Math.max(x,right);bottom=Math.max(y,bottom);
    }
    if(right<left)left=top=right=bottom=12;
    if(left<0||top<0)throw Error('Artwork extends past the map origin. Reduce elevation or move the raised cells inward.');
    if(right-left>=64||bottom-top>=64)
        throw Error('The two planes must fit together in 64 × 64 blocks. Erase distant blocks or reduce the map size.');
    const files={'rooms/Room240.yaml':designRoomYaml(m),
        'graphics/tilesets/LabDesign.png':Uint8Array.from(atob(a.png),c=>c.charCodeAt(0)),
        'graphics/tilesets/LabDesign.yaml':'tile_width: 8\ntile_height: 8\nbpp: 4\ntiles: 936\ntiles_per_row: 16\npreview_palette: RoomPal40\n'};
    for(const l of blockPlanes){
        let csv='';
        for(let y=top;y<=bottom;y++){
            const row=[];
            for(let x=left;x<=right;x++)row.push(blockHex(planes[l][blockKey(x,y)]||0));
            csv+=row.join(',')+'\n';
        }
        files['rooms/maps/LabDesign/'+(l==='fg'?'foreground':'background')+'.csv']=csv;
    }
    files['rooms/maps/LabDesign/heightmap.csv']=[blockHex(left).slice(2)+','+blockHex(top).slice(2),
        ...feedback(m).heightmap.map(row=>row.join(','))].join('\n')+'\n';
    for(const [set,rows] of [['Primary',a.blocks.slice(0,a.split)],['Secondary',a.blocks.slice(a.split)]])
        files['graphics/blocksets/Lab'+set+'.csv']=rows.map(row=>row.join(',')).join('\n')+'\n';
    return files;
}

// The designer selects a cell and a face. Each face crosses a different
// set of complete rectangles on the two staggered native planes.
function faceBlocks(m,x,y,patch,layer){
    const result=new Map();
    const [u,v]=blockOrigin(x+12-cellAt(m,x,y).z,y+12-cellAt(m,x,y).z,'fg');
    for(let j=0;j<patch.words.length;j++){
        const px=u+8*(patch.u+j%patch.cols),py=v+8*(patch.v+Math.floor(j/patch.cols));
        const [bx,by]=blockAtPixel(px,py,layer),key=blockKey(bx,by);
        if(!result.has(key))result.set(key,{key,x:bx,y:by,layer,face:patch.id,slot:result.size});
    }
    return [...result.values()];
}

function projectBlockEdits(m,base){
    const edits={fg:{},bg:{}},owners={fg:{},bg:{}};
    for(const edit of m.blockEdits||[]){
        const {x,y,face,layer,slot,id}=edit;
        const patch=patches(m,x,y,null).find(p=>p.id===face);
        if(!patch)continue; // A lowered face can reappear on a later edit.
        const block=faceBlocks(m,x,y,patch,layer)[slot];
        if(!block)continue;
        edits[layer][block.key]=id;
        (owners[layer][block.key]??=[]).push(edit);
    }
    return {planes:resolveBlocks(base,edits),owners};
}

function setFaceBlock(m,layout,x,y,block,id,suggested){
    const shared=layout.owners[block.layer][block.key]||[];
    m.blockEdits=(m.blockEdits||[]).filter(v=>!shared.includes(v));
    if(id!==null)m.blockEdits.push({x,y,face:block.face,layer:block.layer,slot:block.slot,id,suggested});
    if(!m.blockEdits.length)delete m.blockEdits;
}

function blockPriorities(planes,lib,expected){
    const result=new Map();
    for(const layer of blockPlanes)for(const [key,id] of Object.entries(planes[layer])){
        const [px,py]=blockOrigin(...key.split(',').map(Number),layer);
        lib.blocks[id].forEach((w,i)=>{
            if(!lib.words[w].includes('P')||!lib.pixels[w].some(Boolean))return;
            const u=(px+16)/8+i%2,v=(py+8)/8+(i>>1),k=u+','+v;
            result.set(k,expected.get(k)??{u,v,cells:[]});
        });
    }
    return result;
}
