// Tile IDs are hexadecimal, in the order used by Tileset17. These are
// experimental visual recipes, not original game material IDs.
const materials = {
    moss:  ['6f','70','7f','80','7f','80','6f','70'],
    ice:   ['ab','ac','bb','bc','bb','bc','ab','ac'],
    basalt:['a3','77','b2','b3','b2','b3','a3','77'],
    vein:  ['f6','f7','105','106','105','106','f6','f7']
};
const directions = [[0,-1],[1,0],[0,1],[-1,0]]; // NE, SE, SW, NW
const names = ['NE','SE','SW','NW'];
const tileWord = w=>w.toUpperCase().replace(/^[0-9A-F]+/,id=>id.padStart(4,'0'));
const newCell = (material='void',z=0)=>({material,z,flags:0,type:0,edges:null,depth:[null,null],overrides:{},note:''});
const cellAt = (m,x,y)=>x>=0&&x<m.width&&y>=0&&y<m.height?m.cells[y*m.width+x]:null;
const solid = c=>!!c && c.material!=='void';
const walkable = c=>solid(c)&&!(c.flags&4);
const packed = c=>solid(c)?(c.flags<<12)|(c.z<<8)|c.type:0x4000;

function newMap(width,height,title='Untitled') {
    return {recipe:5,format:'labyrinth-design-v1',tileset:'Tileset17',title,width,height,
        cells:Array.from({length:width*height},()=>newCell())};
}

// A southern warp marker is followed by a normal cell and a type 06
// exit. Check the whole lane, since stairs and northern exits can share
// the same flags. The marker itself still belongs to the walled path.
function southernDoor(m,x,y){
    const c=cellAt(m,x,y);
    if(m.recipe!==5||!walkable(c)||c.material!=='moss')return null;
    const step=c.type===6?2:c.type===0?1:0;
    for(const type of [2,3]){
        const dx=type===2?1:0,dy=1-dx;
        const lane=(offset)=>{
            const startX=x-step*dx+offset*dy,startY=y-step*dy+offset*dx;
            return [type,0,6].every((kind,i)=>{
                const t=cellAt(m,startX+i*dx,startY+i*dy);
                return walkable(t)&&t.z===c.z&&t.type===kind&&t.material==='moss';
            });
        };
        if(lane(0))return {type,step,first:!lane(-1),last:!lane(1)};
    }
    return null;
}

// Two-lane Moss thresholds from room 356. Continue the inner row onto
// the marker, since the adjoining diamonds use halves of the same tiles.
function doorwayFloor(words,door){
    const {step,first,last,type}=door;
    if(first===last)return;
    const se=type===2;
    if(step===0){
        const start=se?6:4;
        const pair=se?(first?['6f','f2']:['f1','70']):(first?['64','80']:['91','73']);
        words.splice(start,2,...pair.map(tileWord));
        return;
    }
    const patterns=se?[
        '6f f2 94H 93H 7f 80 6f 74',
        'f1 70 7f 80 93V 94V 9f 70',
        '6f 74 94H 93H 7f 73 a6 a7',
        '9f 70 7f 73 93V 94V a6 a7'
    ]:[
        '93 94 64 80 64 80 6f 70',
        '6f 70 91 73 91 73 a6 a7',
        '93 94 64 80 a7H a6H 7d 7e',
        '7d 7e 91 73 a7H a6H a6 a7'
    ];
    const pattern=patterns[2*(step-1)+Number(last)];
    words.splice(0,8,...pattern.split(' ').map(tileWord));
}

function geometry(m,x,y) {
    const c=cellAt(m,x,y), neighbours=directions.map(([i,j])=>cellAt(m,x+i,y+j));
    let mask=0;
    neighbours.forEach((n,i)=>{
        if (!walkable(n) || n.z<c.z) mask|=1<<i;
    });
    const doorway=southernDoor(m,x,y);
    const depths=[neighbours[2],neighbours[1]].map((n,i)=>
        c.depth[i]??(doorway?.step?0:Math.max(0,c.z-(solid(n)?n.z:0))));
    return {mask:c.edges??mask,depths,doorway};
}

// Common Labyrinth floor and lip patterns. Quarter patches are combined
// for narrow ledges whose complete eight-word pattern is rare.
function surface(material,mask,recipe) {
    const a=materials[material].slice();
    if (material==='moss') {
        if (mask&1) { a[2]='a9H'; a[3]='a8H'; }
        if (mask&8) { a[0]='a8'; a[1]='a9'; }
        if (mask&2) { a[6]='c8'; a[7]='c9'; }
        if (mask&4) { a[4]='c4'; a[5]='c5'; }
        if (!(mask&8) && mask&4) { a[0]='c6'; a[1]='d5H'; }
        if (!(mask&1) && mask&2) { a[2]='d5'; a[3]='c7'; }
        if (!(mask&2) && mask&1) a[7]='aaH';
        if (!(mask&4) && mask&8) a[4]='aa';
        if (recipe>=2) {
            if ((mask&9)===1) a[1]='aaH';
            if ((mask&9)===8) a[2]='aa';
            if ((mask&6)===2) a[5]='c7';
            if ((mask&6)===4) a[6]='c6';
        }
    }
    return a.map(tileWord);
}

// Slot pairs follow NE, SE, SW, NW. These are visual choices only.
const rimSlots=[[2,3],[6,7],[4,5],[0,1]];
const rimTiles={
    plain:[['7f','80'],['a2','a3'],['9d','9e'],['6f','70']],
    black:[null,['6f','70'],['7f','80'],null],
    dark:[['94H','93H'],['a6','a7'],['a7H','a6H'],['93','94']]
};
function rimStyles(m,x,y,mask){
    const c=cellAt(m,x,y),door=southernDoor(m,x,y);
    return directions.map(([dx,dy],i)=>{
        if(!(mask&(1<<i)))return 'none';
        const style=c.rims?.[i]??'auto';
        if(style!=='auto')return style;
        if(!(m.recipe>=3)||c.edges!==null)return 'blue';
        const n=cellAt(m,x+dx,y+dy);
        if(door?.step)return 'plain';
        if(!n)return 'dark';
        return walkable(n)&&n.z<c.z?'plain':'blue';
    });
}

// Two equal-height floor diamonds share two screen tiles. Evaluate the
// same ordered pair from either cell, before applying local overrides.
function floorJoin(axis,a,b,flags){
    if(axis===0){ // +x, slots 6/7 of a and 0/1 of b
        if(b[2]==='plain')return ['9f','70'];
        if(a[2]==='dark'&&b[2]==='dark')return ['7d','7e'];
        if(a[2]==='blue'||b[2]==='blue'){
            if(b[1]==='dark')return ['9f','70'];
            if(flags&2)return;
            if(a[3]==='plain')return ['c6P','7eP'];
            return ['c6','7e'];
        }
        if(a[0]==='plain')return ['6fP','64HP'];
    }else{ // +y, slots 4/5 of a and 2/3 of b
        if(a[1]==='plain'||b[1]==='plain'||(a[1]==='dark'&&b[1]==='dark'))
            return [a[3]==='blue'||b[3]==='blue'?'aa':'7f','73'];
        if(a[3]==='plain'&&b[3]==='plain')return ['64P','b9P'];
        if(b[3]==='blue'&&(a[0]==='plain'||b[2]==='black'))return ['aa','b9'];
    }
}

function joinFloor(m,x,y,styles,words){
    const c=cellAt(m,x,y);
    for(const [i,[dx,dy]] of directions.entries()){
        if(styles[i]!=='none')continue;
        const n=cellAt(m,x+dx,y+dy);
        if(!walkable(n)||n.z!==c.z||n.material!=='moss')continue;
        const other=rimStyles(m,x+dx,y+dy,geometry(m,x+dx,y+dy).mask);
        if(other[(i+2)%4]!=='none')continue;
        const pair=dx+dy>0?floorJoin(dy,styles,other,n.flags):floorJoin(-dy,other,styles,c.flags);
        if(pair)rimSlots[i].forEach((slot,j)=>words[slot]=tileWord(pair[j]));
    }
}

function floorWords(m,x,y,mask,styles){
    const c=cellAt(m,x,y);
    if(c.material!=='moss')return surface(c.material,mask,m.recipe);
    const blue=styles.reduce((bits,s,i)=>s==='blue'?bits|(1<<i):bits,0);
    const words=surface('moss',blue,m.recipe);
    if(m.recipe>=3&&c.edges===null){
        // A missing diagonal cuts into three level cells. A lower
        // walkable diagonal is a step and does not get a blue corner.
        const corners=[[[3,'c7'],[7,'aaH']],[[5,'c7'],[6,'c6']],
                       [[0,'c6'],[4,'aa']],[[1,'aaH'],[2,'aa']]];
        directions.forEach(([dx,dy],i)=>{
            const j=(i+1)%4,[ex,ey]=directions[j];
            if(styles[i]!=='none'||styles[j]!=='none')return;
            const a=cellAt(m,x+dx,y+dy),b=cellAt(m,x+ex,y+ey);
            if(!walkable(a)||!walkable(b)||a.z!==c.z||b.z!==c.z)return;
            if(walkable(cellAt(m,x+dx+ex,y+dy+ey)))return;
            for(const [slot,w] of corners[i])words[slot]=tileWord(w);
        });
    }
    styles.forEach((s,i)=>{
        if(s==='plain'||s==='dark'||s==='black')
            rimSlots[i].forEach((slot,j)=>words[slot]=tileWord(rimTiles[s][i][j]));
    });
    if(m.recipe>=4){
        // The back sides of a plain drop can obscure the lower path.
        if(styles[0]==='plain'&&!southernDoor(m,x,y)?.step){words[2]='0094HP';words[3]='0093HP';}
        if(styles[3]==='plain'&&!southernDoor(m,x,y)?.step){words[0]='0093P';words[1]='0094P';}
        joinFloor(m,x,y,styles,words);
    }
    return words;
}

function referenceSlot(ref,x,y,z,p,i){
    const u=2*(x-y-ref.offset[0]+ref.offset[1]+ref.rows-1)+p.u+i%p.cols;
    const v=x+y+24-ref.offset[0]-ref.offset[1]-2*z+p.v+Math.floor(i/p.cols);
    return {u,v,bg:ref.planes.bg[v]?.[u],fg:ref.planes.fg[v]?.[u]};
}

// Only reconcile existing edited floor slots at their original elevation.
// Prefer the foreground word, skipping slots obscured by high-priority BG.
function restoreFloorEdits(m,assets){
    if(m.reference!==356)return 0;
    let changed=0;
    m.cells.forEach((c,index)=>{
        const x=index%m.width,y=Math.floor(index/m.width);
        if(!solid(c)||packed(c)!==assets.example[y][x])return;
        for(const [key,v] of Object.entries(c.overrides)){
            if(!key.startsWith('top:'))continue;
            const {fg,bg}=referenceSlot(assets.reference,x,y,c.z,{u:0,v:0,cols:4},Number(key.slice(4)));
            const underlay=patches(m,x,y)[0].background?.includes(Number(key.slice(4)));
            const w=underlay?bg:fg&&parseInt(fg,16)?fg:bg;
            if(!w||!parseInt(w,16)||w===v.word)continue;
            if(fg&&bg&&parseInt(fg,16)&&parseInt(bg,16)&&bg.includes('P')&&!fg.includes('P'))continue;
            v.word=w;
            changed++;
        }
    });
    return changed;
}

// Recognise only original low-priority masks over opaque floor words.
// A void alone does not distinguish a black mask from a blue wall.
function applyReferenceMasks(m,assets){
    if(m.reference!==356)return 0;
    let count=0;
    m.cells.forEach((c,index)=>{
        const x=index%m.width,y=Math.floor(index/m.width);
        if(c.material!=='moss'||packed(c)!==assets.example[y][x])return;
        for(const edge of [1,2]){
            if(!(geometry(m,x,y).mask&(1<<edge)))continue;
            const [a,b]=rimSlots[edge].map(i=>referenceSlot(assets.reference,x,y,c.z,{u:0,v:0,cols:4},i));
            const match=edge===2?a.bg==='007F'&&b.bg==='0080'&&
                ['00AE','00B7H'].includes(a.fg)&&b.fg==='00B6H':
                a.bg==='006F'&&b.bg==='0070'&&a.fg==='00B6'&&b.fg==='00B7';
            if(!match||c.rims&&c.rims[edge]!=='auto')continue;
            c.rims??=Array(4).fill('auto');
            c.rims[edge]='black';
            // Older designs duplicated the opaque corner on both patches.
            // Move it to FG alone and reveal the original floor underneath.
            const top=c.overrides['top:4'];
            if(edge===2&&a.fg==='00AE'&&top?.word===a.fg&&c.overrides['left0:0']?.word===a.fg)
                top.word=a.bg;
            count++;
        }
    });
    return count;
}

// Patches are anchored at the cell's top-left bounding box. Side patches
// span three tile rows for the sloping upper and lower ends of a 16px band.
function patches(m,x,y,priority=m.autoPriority?findOverlaps(m).tiles:null) {
    const c=cellAt(m,x,y);
    if (!solid(c)) return [];
    const {mask,depths,doorway}=geometry(m,x,y);
    const result=[];
    function add(id,u,v,cols,recipe) {
        const auto=recipe.map(tileWord);
        const words=auto.map((w,i)=>c.overrides[id+':'+i]?.word??w);
        result.push({id,u,v,cols,auto,words});
    }
    const styles=rimStyles(m,x,y,mask);
    const floor=floorWords(m,x,y,mask,styles);
    const useDoor=doorway&&c.edges===null&&styles.every((style,i)=>
        style==='none'||!c.rims||c.rims[i]==='auto');
    if(useDoor)doorwayFloor(floor,doorway);
    add('top',0,0,4,floor);
    if(useDoor&&doorway.step&&doorway.first!==doorway.last)result[0].threshold=true;
    for(let side=0;side<2;side++){
        const edge=side?1:2,style=styles[edge];
        if(style==='black'&&c.material==='moss'){
            // Full BG floor tiles and a low FG triangle share the same
            // screen slots. The blue NW junction in 356 has a short cap.
            const cap=!side&&styles[3]==='blue'&&depths[0]>0;
            const pair=side?['b6','b7']:[cap?'ae':'b7H','b6H'];
            const below=cap?['77','87','87','97']:['0','0','0','0'];
            (result[0].background??=[]).push(...rimSlots[edge]);
            add(side?'right0':'left0',side*2,1,2,[...pair,...below]);
            result.at(-1).overlay=true;
            // A silhouette cuts off earlier projections in the drop below it.
            result.at(-1).clearRows=2*depths[side];
            continue;
        }
        for(let k=0;k<depths[side];k++) {
            const first=side?['c8','c9','a3','77','77','87']:['c4','c5','6a','c0','7a','ce'];
            if(style==='plain'||style==='dark')first.splice(0,2,...rimTiles[style][edge]);
            const repeat=side?['77','87','87','97','77','87']:['7a','ce','69HV','79','bd','89'];
            const middle=side?['a3','77','77','87','a3','77']:['6a','c0','cd','ce','6a','c0'];
            const body=m.recipe>=2 && k<depths[side]-1?middle:repeat;
            add((side?'right':'left')+k,side*2,1+2*k,2,k?body:first);
        }
    }
    // The priority bit belongs to a projected tile, not the walkable
    // heightmap cell behind it. All fragments at that position agree
    // unless explicitly edited. Keep native BG underlays on the low plane.
    if(priority)for(const p of result){
        for(let i=0;i<p.words.length;i++){
            if(p.background?.includes(i))continue;
            const u=2*(x-y)+p.u+i%p.cols;
            const v=x+y-2*c.z+p.v+Math.floor(i/p.cols);
            const high=priority.has(u+','+v);
            const flag=w=>w.replace(/P$/,'')+(high&&parseInt(w,16)?'P':'');
            p.auto[i]=flag(p.auto[i]);
            const edit=c.overrides[p.id+':'+i];
            if(!edit||edit.generated)p.words[i]=flag(p.words[i]);
        }
    }
    return result;
}

// Pixel membership makes abutting masks disjoint even on the 2:1 slopes.
function containsPixel(p,x,y) {
    if(p.threshold)return x>=0&&x<32&&y>=0&&y<16;
    if(p.overlay)return x>=p.u*8&&x<p.u*8+16&&y>=8&&y<32;
    if(p.background?.includes(Math.floor(y/8)*4+Math.floor(x/8)))return true;
    const inset=Math.floor(Math.abs(x-15.5)/2+.5);
    if(p.id==='top') return x>=0&&x<32&&y>=inset&&y<16-inset;
    const start=16-inset+(p.v-1)*8;
    return x>=p.u*8 && x<p.u*8+16 && y>=start && y<start+16;
}

function feedback(m) {
    const priority=m.autoPriority?findOverlaps(m).tiles:null;
    const edits=new Map();
    for(const edit of m.blockEdits||[]){
        const index=edit.y*m.width+edit.x;
        if(!edits.has(index))edits.set(index,[]);
        edits.get(index).push(edit);
    }
    return {...m,heightmap:Array.from({length:m.height},(_,y)=>
        m.cells.slice(y*m.width,(y+1)*m.width).map(c=>packed(c).toString(16).padStart(4,'0'))),
        review:m.cells.flatMap((c,i)=>{
            if (!edits.has(i) && !c.note && !Object.keys(c.overrides).length) return [];
            const x=i%m.width,y=Math.floor(i/m.width);
            return [{x,y,...geometry(m,x,y),blockEdits:edits.get(i),patches:patches(m,x,y,priority),note:c.note,overrides:c.overrides}];
        })};
}

function parseDesign(text,count,example) {
    const m=JSON.parse(text);
    const int=(v,max)=>Number.isInteger(v)&&v>=0&&v<=max;
    const valid=w=>typeof w==='string'&&/^[0-9A-F]{4}H?V?P?$/.test(w)&&parseInt(w,16)<count;
    const bad=()=>{throw Error('Invalid Labyrinth design. Open an exported v1 JSON file.');};
    if (m?.autoPriority!==undefined&&typeof m.autoPriority!=='boolean')bad();
    if (m?.recipe!==undefined&&!int(m.recipe,5))bad();
    if (m?.format!=='labyrinth-design-v1'||m.tileset!=='Tileset17'||typeof m.title!=='string'||
        !int(m.width,64)||!int(m.height,64)||!m.width||!m.height||
        !Array.isArray(m.cells)||m.cells.length!==m.width*m.height) bad();
    for (const c of m.cells) {
        if (!c||!['void',...Object.keys(materials)].includes(c.material)||!int(c.flags,15)||!int(c.type,255)||
            !int(c.z,15)||!(c.edges===null||int(c.edges,15))||typeof c.note!=='string'||
            !Array.isArray(c.depth)||c.depth.length!==2||!c.depth.every(n=>n===null||int(n,15))||
            !c.overrides||typeof c.overrides!=='object'||Array.isArray(c.overrides)) bad();
        if(c.rims!==undefined&&(!Array.isArray(c.rims)||c.rims.length!==4||
            !c.rims.every((s,i)=>['auto','blue','plain','dark'].includes(s)||(s==='black'&&(i===1||i===2)))))bad();
        for (const [key,v] of Object.entries(c.overrides)) {
            if (!/^(top:[0-7]|(left|right)([0-9]|1[0-4]):[0-5])$/.test(key)||
                !valid(v?.word)||!valid(v?.suggested)) bad();
        }
    }
    if(m.blockEdits!==undefined){
        if(!Array.isArray(m.blockEdits))bad();
        for(const e of m.blockEdits){
            if(!e||!int(e.x,m.width-1)||!int(e.y,m.height-1)||
               !['bg','fg'].includes(e.layer)||!int(e.id,1023)||!int(e.suggested,1023)||
               typeof e.face!=='string'||!/^(top|(left|right)([0-9]|1[0-4]))$/.test(e.face)||
               !int(e.slot,e.face==='top'?2:1))bad();
        }
    }
    if (m.reference===356 && (!example||m.width!==example[0].length||m.height!==example.length)) bad();
    delete m.review;
    delete m.heightmap;
    return m;
}
