const $=id=>document.getElementById(id);
const source=atob(assets.pixels),lib=blockLibrary(assets,source),original=originalPlanes(assets);
const canvas=$('view'),ctx=canvas.getContext('2d');
function roomProject(){
    const h=assets.height,m=newMap(h[0].length,h.length,'Room 356');
    m.reference=356;
    m.autoPriority=true;
    m.cells=h.flat().map(w=>({...newCell(w===0x4000?'void':'moss',(w>>8)&15),flags:w>>12,type:w&255}));
    return newBlockProject(m,'original');
}
function blankProject(w,h,start){
    if(start==='demo'){w=12;h=12;}
    const m=newMap(w,h,start==='demo'?'The Crossing':'Untitled');
    m.autoPriority=true;
    if(start==='moss')m.cells=m.cells.map(()=>newCell('moss',2));
    if(start==='demo')for(let y=1;y<11;y++)for(let x=1;x<11;x++){
        if(x>=4&&x<=7&&y>=4&&y<=7&&x!==5&&x!==6)continue;
        m.cells[y*w+x]=newCell(x>=5&&x<=6&&y>=4&&y<=7?'ice':'moss',x>7&&y<5?4:x<4&&y>7?3:2);
    }
    return newBlockProject(m);
}
const storage='labyrinth-blocks-v1';
let project=roomProject(),base,planes,layer='fg',tool='Select',brush=0,selected=[12,12],pos=0;
let scale=1,ox=0,oy=0,drag=null,space=false,hover=null,usage=[],terrainBrush=newCell('moss',2);
const past=[],future=[],images=new Map();
const copy=c=>JSON.parse(JSON.stringify(c));
function remember(){
    past.push(JSON.stringify(project));if(past.length>40)past.shift();future.length=0;
}
function historyStep(from,to){
    if(!from.length)return;
    to.push(JSON.stringify(project));project=JSON.parse(from.pop());
    pos=Math.min(pos,project.terrain.cells.length-1);
    rebuild();saveDraft();
}
function saveDraft(){
    try{localStorage.setItem(storage,JSON.stringify(project));$('status').textContent='Draft saved';}
    catch{$('status').textContent='Save JSON to keep edits';}
}
function rebuild(){
    base=project.base==='original'?original:matchBlocks(project.terrain,source,lib);
    resolve();
}
function resolve(){
    planes=resolveBlocks(base,project.edits);
    usage=lib.blocks.map(()=>0);
    for(const l of blockPlanes)for(const id of Object.values(planes[l]))usage[id]++;
    refresh();library();
}
function replace(p){
    remember();project=p;startProject();saveDraft();
}
function startProject(){
    pos=Math.max(0,project.terrain.cells.findIndex(solid));
    layer=project.base==='original'?'fg':'terrain';tool='Select';hover=null;
    rebuild();
    const entries=Object.entries(planes.fg);
    const entry=entries[Math.floor(entries.length/2)]||Object.entries(planes.bg)[0];
    selected=entry?entry[0].split(',').map(Number):[12,12];brush=entry?.[1]||1;
    refresh();fit();
}
function blockImage(id,pass='all'){
    const key=id+pass;
    if(images.has(key))return images.get(key);
    const b=document.createElement('canvas');b.width=b.height=16;
    const g=b.getContext('2d');
    lib.blocks[id].forEach((word,i)=>{
        const high=lib.words[word].includes('P');
        if(pass!=='all'&&high!==(pass==='high'))return;
        lib.pixels[word].forEach((n,j)=>{
            if(!n)return;
            g.fillStyle=assets.palette[n&15];g.fillRect(8*(i%2)+j%8,8*(i>>1)+(j>>3),1,1);
        });
    });
    images.set(key,b);return b;
}
function locationOf(i){
    const m=project.terrain,x=i%m.width,y=Math.floor(i/m.width),c=m.cells[i];
    return [(x-y)*16,(x+y)*8-(solid(c)?c.z*16:0)];
}
function diamond(i,color){
    const [x,y]=locationOf(i);
    ctx.beginPath();ctx.moveTo(x,y-8);ctx.lineTo(x+16,y);ctx.lineTo(x,y+8);ctx.lineTo(x-16,y);
    ctx.closePath();ctx.strokeStyle=color;ctx.stroke();
}
function draw(){
    ctx.setTransform(1,0,0,1,0,0);ctx.clearRect(0,0,canvas.width,canvas.height);
    ctx.setTransform(scale,0,0,scale,ox,oy);ctx.imageSmoothingEnabled=false;
    $('zoom').textContent=Math.round(scale*100)+'%';
    const terrain=layer==='terrain',m=project.terrain;
    ctx.lineWidth=1/scale;
    for(const pass of ['low','high'])for(const l of blockPlanes)if($(l).checked){
        for(const [key,id] of Object.entries(planes[l])){
            const [x,y]=blockOrigin(...key.split(',').map(Number),l);
            ctx.drawImage(blockImage(id,pass),x,y);
            if(pass==='high'&&$('priority').checked){
                ctx.fillStyle='#ff55958c';
                lib.blocks[id].forEach((w,i)=>{if(lib.words[w].includes('P'))ctx.fillRect(x+i%2*8,y+(i>>1)*8,8,8);});
            }
        }
    }
    if(terrain){
        m.cells.forEach((c,i)=>{
            if($('grid').checked||!solid(c)||drag?.stroke)diamond(i,solid(c)?'#e6fffb55':'#65899260');
        });
        ctx.lineWidth=2/scale;diamond(pos,'#ffcd72');if(Number.isInteger(hover))diamond(hover,'#fff');
    }else{
        const box=(xy,col)=>{ctx.strokeStyle=col;ctx.strokeRect(...blockOrigin(...xy,layer),16,16);};
        if($('grid').checked){
            const first=Math.floor((-ox/scale+16)/16);
            for(let j=first;j<=first+canvas.width/scale/16+1;j++){
                const y0=-8+8*((j-Number(layer==='bg'))&1);
                for(let y=y0+16*Math.floor((-oy/scale-y0)/16);y<(canvas.height-oy)/scale;y+=16){
                    ctx.strokeStyle='#a5ffef40';ctx.strokeRect(16*j-16,y,16,16);
                }
            }
        }
        if($('pins').checked)for(const k of Object.keys(project.edits[layer]))box(k.split(',').map(Number),'#ffbc4c');
        ctx.lineWidth=2/scale;box(selected,'#76f8cf');
        if(Array.isArray(hover)){
            if(tool==='Paint'){
                ctx.globalAlpha=.7;ctx.drawImage(blockImage(brush),...blockOrigin(...hover,layer));ctx.globalAlpha=1;
            }
            box(hover,'#fff');
        }
    }
}
function fit(){
    const m=project.terrain;
    let x0=-16*m.height,x1=16*m.width,y0=-8,y1=(m.width+m.height)*8;
    for(const l of blockPlanes)for(const k of Object.keys(planes[l])){
        const [x,y]=blockOrigin(...k.split(',').map(Number),l);
        x0=Math.min(x0,x);x1=Math.max(x1,x+16);y0=Math.min(y0,y);y1=Math.max(y1,y+16);
    }
    scale=Math.max(.15,Math.min(6,(canvas.width-42)/(x1-x0),(canvas.height-62)/(y1-y0)));
    scale=Math.floor(scale*8)/8||.15;
    ox=Math.round((canvas.width-scale*(x0+x1))/2);oy=Math.round((canvas.height-scale*(y0+y1))/2);
    draw();
}
function zoom(f,x=canvas.width/2,y=canvas.height/2){
    const next=Math.max(.15,Math.min(14,scale*f));
    ox=Math.round(x-(x-ox)*next/scale);oy=Math.round(y-(y-oy)*next/scale);scale=next;draw();
}
function resize(){
    canvas.width=canvas.clientWidth;canvas.height=canvas.clientHeight;fit();
}
function plan(){
    const m=project.terrain,c=$('mini'),s=Math.min(10,Math.max(2,Math.floor(130/m.width)));
    c.width=m.width*s;c.height=m.height*s;const g=c.getContext('2d');
    m.cells.forEach((cell,i)=>{
        g.fillStyle=i===pos&&layer==='terrain'?'#ffcc75':!solid(cell)?'#28383f':!walkable(cell)?'#ed7d76':'hsl(163 43% '+(36+cell.z*3)+'%)';
        g.fillRect(i%m.width*s,Math.floor(i/m.width)*s,s-1,s-1);
    });
}
function library(){
    const host=$('library'),f=$('filter').value,q=$('search').value.trim().toUpperCase();
    const near=f==='similar'&&!q;
    const ids=near?similarBlocks(lib,planes[layer]?.[selected.join(',')]||0):lib.order.filter(id=>q?blockHex(id).endsWith(q):
        f==='used'?usage[id]:f==='primary'?id<assets.split:f==='secondary'?id>=assets.split:
        f==='high'?lib.blocks[id].some(w=>lib.words[w].includes('P')):true);
    if(!near)ids.sort((a,b)=>f==='used'&&!q?usage[b]-usage[a]||a-b:a-b);
    $('total').textContent=ids.length+' / 1024';host.replaceChildren();
    for(const id of ids){
        const b=document.createElement('button'),c=document.createElement('canvas');
        c.width=c.height=16;c.getContext('2d').drawImage(blockImage(id),0,0);
        b.append(c,blockHex(id));b.dataset.id=id;b.classList.toggle('on',brush===id);
        b.title=assets.blocks[id].join(' ')+' · '+usage[id]+' placed';
        host.append(b);
    }
}
function panel(){
    if(layer==='terrain')return;
    const key=selected.join(','),id=planes[layer][key]||0,edited=Object.hasOwn(project.edits[layer],key);
    $('position').textContent=layer.toUpperCase()+' · '+selected.join(', ');
    $('placement').textContent='Current '+blockHex(id)+' · source '+blockHex(base[layer][key]||0)+(edited?' · edited':'');
    $('reset').disabled=!edited;$('clear').disabled=!Object.keys(project.edits[layer]).length;
    const g=$('thumb').getContext('2d');g.clearRect(0,0,16,16);g.drawImage(blockImage(brush),0,0);
    $('brush').textContent='Brush '+blockHex(brush)+' · '+(brush<assets.split?'BT17_00':'BT17_02');
    const w=assets.blocks[brush].map(v=>v.toUpperCase());
    $('words').textContent=w.slice(0,2).join('  ')+'\n'+w.slice(2).join('  ');
    $('frequency').textContent=usage[brush]+' here · '+lib.usage[brush]+' in room 356';
    const old=$('library').querySelector('.on');if(old)old.classList.remove('on');
    $('library').querySelector('[data-id="'+brush+'"]')?.classList.add('on');
}
function refresh(){
    const m=project.terrain,terrain=layer==='terrain',c=tool==='Paint'?terrainBrush:m.cells[pos];
    $('title').value=m.title;$('mode').value=project.base;$('mode').options[0].disabled=m.reference!==356;
    $('explain').textContent=project.base==='original'?'Original planes are fixed. Choose From heightmap to regenerate artwork.':
        'Approximate fit from the terrain using existing blocks. Manual placements take precedence.';
    $('undo').disabled=!past.length;$('redo').disabled=!future.length;
    $('blockPanel').hidden=terrain;$('terrainPanel').hidden=!terrain;
    $('size').textContent=m.width+' × '+m.height;
    $('stats').textContent=Object.keys(planes.bg).length+' BG · '+Object.keys(planes.fg).length+' FG · '+usage.filter(Boolean).length+' IDs';
    for(const [id,l] of [['editFG','fg'],['editBG','bg'],['terrain','terrain']])$(id).classList.toggle('on',l===layer);
    $('tools').replaceChildren();
    for(const name of terrain?['Select','Paint','Raise','Lower','Erase']:['Select','Paint','Pick','Erase','Reset']){
        const b=document.createElement('button');b.textContent=name;b.classList.toggle('on',tool===name);
        b.onclick=()=>{if(terrain&&name==='Paint'&&tool!=='Paint'&&solid(m.cells[pos]))terrainBrush=copy(m.cells[pos]);tool=name;refresh();};
        $('tools').append(b);
    }
    $('hint').textContent=terrain?'Edit floor cells on the map or plan.':tool==='Select'?'Select a position, then choose a brush or pick its block.':tool+' on '+layer.toUpperCase()+' · Shift-click to sample';
    $('cell').textContent=tool==='Paint'?'Paint brush':'Cell '+pos%m.width+', '+Math.floor(pos/m.width);
    for(const k of ['material','z','type','flags'])$(k).value=c[k];
    $('packed').textContent=blockHex(packed(c));$('auto').checked=!!m.autoPriority;
    panel();plan();draw();
}
function switchLayer(l){
    layer=l;hover=null;tool='Select';if(l!=='terrain')$(l).checked=true;
    if(!usage.some(Boolean))$('filter').value='all';
    refresh();library();
}
$('editFG').onclick=()=>switchLayer('fg');$('editBG').onclick=()=>switchLayer('bg');$('terrain').onclick=()=>switchLayer('terrain');
$('filter').onchange=$('search').oninput=library;
$('library').onclick=e=>{
    const b=e.target.closest('button');if(!b)return;
    brush=Number(b.dataset.id);tool='Paint';refresh();
};
$('mode').onchange=()=>{remember();project.base=$('mode').value;rebuild();saveDraft();fit();};
$('title').onchange=()=>{remember();project.terrain.title=$('title').value;refresh();saveDraft();};
for(const k of ['material','z','type','flags'])$(k).onchange=()=>{
    if(!$(k).checkValidity()||$(k).value==='')return refresh();
    const value=k==='material'?$(k).value:Number($(k).value);
    if(tool==='Paint'){terrainBrush[k]=value;refresh();return;}
    remember();project.terrain.cells[pos][k]=value;rebuild();saveDraft();
};
$('auto').onchange=()=>{remember();project.terrain.autoPriority=$('auto').checked;rebuild();saveDraft();};
function stamp(action){
    const k=selected.join(',');
    if(action==='Reset')delete project.edits[layer][k];
    else project.edits[layer][k]=action==='Erase'?0:brush;
}
function pick(){brush=planes[layer][selected.join(',')]||0;panel();}
$('pick').onclick=pick;
$('apply').onclick=$('reset').onclick=$('clear').onclick=e=>{
    remember();
    if(e.target.id==='clear')project.edits[layer]={};
    else stamp(e.target.id==='reset'?'Reset':'Paint');
    resolve();saveDraft();
};
function cursor(e){
    const px=(e.offsetX-ox)/scale,py=(e.offsetY-oy)/scale;
    if(layer!=='terrain'){
        const q=blockAtPixel(px,py,layer);
        return q.every(v=>v>=0&&v<=126)?q:null;
    }
    let hit=null,front=-1;
    project.terrain.cells.forEach((c,i)=>{
        const [x,y]=locationOf(i),depth=i%project.terrain.width+Math.floor(i/project.terrain.width)+(solid(c)?128:0);
        if(Math.abs(px-x)+2*Math.abs(py-y)<=16&&depth>front){hit=i;front=depth;}
    });
    return hit;
}
function stroke(hit){
    if(hit===null||drag.seen.has(String(hit)))return;
    if(!drag.seen.size)remember();
    drag.seen.add(String(hit));
    if(layer==='terrain'){
        pos=hit;const cells=project.terrain.cells,c=cells[pos];
        if(tool==='Erase')cells[pos]=newCell();
        if(tool==='Paint')cells[pos]={...copy(terrainBrush),overrides:{},note:c.note};
        if(tool==='Raise'||tool==='Lower'){
            if(!solid(c)&&tool==='Raise')c.material='moss';
            c.z=Math.min(15,Math.max(0,c.z+(tool==='Raise'?1:-1)));
        }
        plan();
    }else{
        selected=hit;stamp(tool);planes=resolveBlocks(base,project.edits);panel();
    }
    draw();
}
canvas.onpointerdown=e=>{
    const hit=cursor(e);
    if(e.button===1||space)drag={pan:true,x:e.clientX-ox,y:e.clientY-oy};
    else if(hit===null||e.button!==0)return;
    else if(layer!=='terrain'&&(e.shiftKey||tool==='Pick')){selected=hit;pick();if($('filter').value==='similar')library();draw();return;}
    else if(tool==='Select'){if(layer==='terrain')pos=hit;else{
        selected=hit;pick();
        if($('filter').value==='similar')library();
    }
        refresh();return;}
    else{drag={stroke:true,seen:new Set()};stroke(hit);}
    canvas.setPointerCapture(e.pointerId);
};
canvas.onpointermove=e=>{
    if(drag?.pan){ox=e.clientX-drag.x;oy=e.clientY-drag.y;draw();return;}
    hover=cursor(e);if(drag?.stroke)stroke(hover);else draw();
};
canvas.onpointerleave=()=>{hover=null;draw();};
canvas.onlostpointercapture=()=>{
    const changed=drag?.seen?.size;drag=null;
    if(changed){if(layer==='terrain')rebuild();else resolve();saveDraft();}
};
$('mini').onclick=e=>{
    const m=project.terrain;
    pos=Math.floor(e.offsetX*m.width/e.target.clientWidth)+m.width*Math.floor(e.offsetY*m.height/e.target.clientHeight);
    switchLayer('terrain');
};
$('fit').onclick=fit;$('minus').onclick=()=>zoom(.8);$('plus').onclick=()=>zoom(1.25);
canvas.onwheel=e=>{e.preventDefault();zoom(e.deltaY>0?.8:1.25,e.offsetX,e.offsetY);};
for(const id of ['bg','fg','grid','pins','priority'])$(id).onchange=draw;
$('undo').onclick=()=>historyStep(past,future);$('redo').onclick=()=>historyStep(future,past);
document.onkeydown=e=>{
    if($('setup').open||e.target.matches('input,select,textarea'))return;
    if(e.code==='Space'){space=true;e.preventDefault();}
    const move={ArrowLeft:[-1,0],ArrowRight:[1,0],ArrowUp:[0,-1],ArrowDown:[0,1]}[e.key];
    if(move){
        e.preventDefault();
        const [dx,dy]=move,m=project.terrain;
        if(layer==='terrain'){
            const x=pos%m.width+dx,y=Math.floor(pos/m.width)+dy;
            if(cellAt(m,x,y))pos=y*m.width+x;
        }else{
            const [x,y]=blockOrigin(...selected,layer);
            const next=blockAtPixel(x+8+dx*16,y+4+dy*16,layer);
            if(next.every(n=>n>=0&&n<=126))selected=next;
            if($('filter').value==='similar')library();
        }
        refresh();
    }
    if((e.ctrlKey||e.metaKey)&&['z','y'].includes(e.key.toLowerCase())){
        e.preventDefault();$(e.shiftKey||e.key.toLowerCase()==='y'?'redo':'undo').click();
    }
};
document.onkeyup=e=>{if(e.code==='Space')space=false;};window.onblur=()=>{space=false;};
$('new').onclick=()=>$('setup').showModal();$('cancel').onclick=()=>$('setup').close();
$('dimensions').onsubmit=e=>{
    e.preventDefault();$('setup').close();replace(blankProject(Number($('width').value),Number($('height').value),$('start').value));
};
$('example').onclick=()=>replace(roomProject());
$('open').onclick=()=>$('file').click();
$('file').onchange=async()=>{
    try{if($('file').files[0])replace(parseBlocks(await $('file').files[0].text(),assets,source.length/64));}
    catch(err){alert(err.message);}
    $('file').value='';
};
function download(blob,ext){
    const a=document.createElement('a');a.href=URL.createObjectURL(blob);
    a.download=(project.terrain.title.replace(/[^a-z0-9_-]/gi,'-')||'Labyrinth')+'-blocks'+ext;
    a.click();setTimeout(()=>URL.revokeObjectURL(a.href),2000);
}
$('save').onclick=()=>download(new Blob([JSON.stringify(project,null,2)],{type:'application/json'}),'.json');
$('export').onclick=()=>{
    try{download(packOverlay(blockFiles(project,planes,assets)),'.zip');}
    catch(err){alert(err.message);}
};
try{
    const draft=localStorage.getItem(storage);
    if(draft)project=parseBlocks(draft,assets,source.length/64);
}catch{$('status').textContent='Draft unavailable';}
startProject();window.onresize=resize;resize();
