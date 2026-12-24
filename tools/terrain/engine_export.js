// Resolve clipped diamonds in the same painter order as the designer.
// Bits 4 and 5 tag visible pixels with priority and surface membership.
function rasterDesign(m,source,priority=m.autoPriority?findOverlaps(m).tiles:null) {
    const tiles=new Map();
    const cells=m.cells.map((c,i)=>({x:i%m.width,y:Math.floor(i/m.width)}));
    cells.sort((a,b)=>(a.x+a.y)-(b.x+b.y));
    for(const {x,y} of cells) for(const p of patches(m,x,y,priority)) {
        if(p.clearRows){
            const u=2*(x-y)+p.u,v=x+y-2*cellAt(m,x,y).z+p.v+1;
            for(let row=0;row<p.clearRows;row++)for(let dx=0;dx<p.cols;dx++)
                tiles.delete((u+dx)+","+(v+row));
        }
        p.words.forEach((word,i)=>{
            const a=p.u+i%p.cols,b=p.v+Math.floor(i/p.cols);
            const u=2*(x-y)+a,v=x+y-2*cellAt(m,x,y).z+b,key=u+','+v;
            if(!tiles.has(key)) tiles.set(key,{u,v,data:new Uint8Array(64)});
            const t=tiles.get(key),data=t.data;
            const background=p.background?.includes(i);
            // Retain the native pair while it owns the entire output slot.
            // Later overlapping geometry falls back to normal compositing.
            let painted=0;
            const flip=(word.includes('H')?7:0)|(word.includes('V')?56:0);
            const tag=(word.includes('P')?16:0)|(p.id==='top'?32:0);
            const base=parseInt(word,16)*64;
            for(let j=0;j<64;j++){
                const color=source.charCodeAt(base+(j^flip));
                if(color && containsPixel(p,a*8+j%8,b*8+(j>>3))){
                    data[j]=color|tag;
                    painted++;
                }
            }
            if(background&&!word.includes('P')&&painted===64) t.native={bg:word};
            else if(p.overlay&&i<2&&t.native?.bg) t.native.fg=word;
            else if(p.overlay&&i>=2&&painted===64) t.native={fg:word};
            else if(painted) delete t.native;
        });
    }
    return tiles;
}

function compileDesign(m,source) {
    const sheet=[],lookup=new Map(),blocks=new Map();
    const hex=n=>n.toString(16).padStart(4,'0');
    function register(tile){
        const id=hex(sheet.length);
        sheet.push(tile);
        for(const [flip,suffix] of [[0,''],[7,'H'],[56,'V'],[63,'HV']]){
            const key=String.fromCharCode(...tile.map((_,i)=>tile[i^flip]));
            if(!lookup.has(key)) lookup.set(key,id+suffix);
        }
        return id;
    }
    for(let i=0;i<source.length;i+=64)
        register(Uint8Array.from(source.slice(i,i+64),s=>s.charCodeAt(0)));
    let left=63,top=63,right=0,bottom=0;
    function place(u,v,bg,tile,high,native){
        // Invert RoomLayers' staggered block projection. The heightmap
        // starts at world cell (12,12). BG is displaced one block right.
        const d=Math.floor(u/2)-Number(bg),k=Math.floor((v-d)/2);
        const x=d+k+12,y=k+12,slot=2*(v-d-2*k)+(u&1);
        if(x<0||y<0) throw Error('Artwork extends past the map origin. Move raised cells inward or reduce their height.');
        left=Math.min(left,x);top=Math.min(top,y);
        right=Math.max(right,x);bottom=Math.max(bottom,y);
        const key=[bg,x,y].join(',');
        if(!blocks.has(key)) blocks.set(key,Array(4).fill('0000'));
        const word=native??lookup.get(String.fromCharCode(...tile))??register(tile);
        blocks.get(key)[slot]=word+(high?'P':'');
    }
    for(const {u,v,data,native} of rasterDesign(m,source).values()){
        if(native?.fg){
            if(native.bg)place(u,v,true,null,false,native.bg);
            place(u,v,false,null,false,native.fg);
            continue;
        }
        const high=data.map(c=>c&16?c&15:0),low=data.map(c=>c&16?0:c&15);
        const priority=high.some(Boolean);
        if(priority) place(u,v,false,high,true);
        if(low.some(Boolean)) place(u,v,priority||!data.some(c=>c&32),low,false);
    }
    if(!blocks.size) left=top=right=bottom=12;
    const width=right-left+1,height=bottom-top+1;
    if(width>64||height>64) throw Error('Projected artwork exceeds the 64 × 64 block limit.');
    if(sheet.length>2048) throw Error('More than 2048 tiles. Reduce the number of distinct tile combinations.');
    const blank='0000,0000,0000,0000',ids=new Map([[blank,0]]);
    function plane(bg){
        let csv='';
        for(let y=top;y<=bottom;y++){
            const row=[];
            for(let x=left;x<=right;x++){
                const block=blocks.get([bg,x,y].join(','))?.join(',')??blank;
                if(!ids.has(block)) ids.set(block,ids.size);
                row.push(hex(ids.get(block)));
            }
            csv+=row.join(',')+'\n';
        }
        return csv;
    }
    const files={
        'rooms/maps/LabDesign/foreground.csv':plane(false),
        'rooms/maps/LabDesign/background.csv':plane(true),
        'rooms/maps/LabDesign/heightmap.csv':[hex(left).slice(2)+','+hex(top).slice(2),
            ...feedback(m).heightmap.map(row=>row.join(','))].join('\n')+'\n',
        'graphics/blocksets/LabPrimary.csv':blank+'\n',
        'graphics/blocksets/LabSecondary.csv':([...ids.keys()].slice(1).join('\n')||blank)+'\n'
    };
    if(ids.size>1024) throw Error('More than 1024 distinct blocks. Simplify the artwork.');
    files['graphics/tilesets/LabDesign.yaml']=`tile_width: 8
tile_height: 8
bpp: 4
tiles: ${sheet.length}
tiles_per_row: 16
preview_palette: RoomPal40
`;
    files['rooms/Room240.yaml']=designRoomYaml(m);
    return {sheet,files};
}

function designRoomYaml(m){
    const zs=m.cells.filter(solid).map(c=>c.z);
    return `Room240:
  index: 240
  name: Room240
  display_name: ${JSON.stringify(m.title)}
  map: LabDesign
  tileset: LabDesign
  pri_blockset: LabPrimary
  sec_blockset: LabSecondary
  room_palette: RoomPal40
  bgm: 13
  room_z_begin: ${zs.length?Math.min(...zs):0}
  room_z_end: ${zs.length?Math.max(...zs):0}
  fall_destination: none
  climb_destination: none
  room_visit_flag: -1
  lifestock_flag: -1
  entities: []
  warps: []
  doors: []
  tileswaps: []
  flags:
    entity_visibility: []
    one_time_events: []
    multiple_entity_hides: []
    locked_doors: []
    sacred_trees: []
    permanent_switches: []
    room_transitions: []
    tileswaps: []
    locked_door_tileswaps: []
    tree_warps: []
`;
}

// Small offline encoders. Keep palette indices intact (canvas PNG export
// would turn them into RGBA), and store the already compressed PNG in ZIP.
function crc32(bytes){
    let c=-1;
    for(const b of bytes){
        c^=b;
        for(let i=0;i<8;i++) c=(c>>>1)^((c&1)?0xedb88320:0);
    }
    return ~c;
}
const little=(n,len=4)=>Array.from({length:len},(_,i)=>(n>>>(8*i))&255);
const big=n=>little(n).reverse();
const utf8=s=>new TextEncoder().encode(s);
function pngChunk(name,data=[]){
    const bytes=new Uint8Array([...utf8(name),...data]);
    return new Uint8Array([...big(data.length),...bytes,...big(crc32(bytes))]);
}
async function indexedSheet(sheet,palette){
    const height=Math.ceil(sheet.length/16)*8,rows=new Uint8Array(height*129);
    sheet.forEach((tile,i)=>{
        for(let y=0;y<8;y++) rows.set(tile.subarray(y*8,y*8+8),129*((i>>4)*8+y)+1+(i%16)*8);
    });
    const compressed=new Blob([rows]).stream().pipeThrough(new CompressionStream('deflate'));
    const png=new Blob([new Uint8Array([137,80,78,71,13,10,26,10]),
        pngChunk('IHDR',[...big(128),...big(height),8,3,0,0,0]),
        pngChunk('PLTE',palette.flatMap(c=>big(parseInt(c.slice(1),16)).slice(1))),
        pngChunk('IDAT',new Uint8Array(await new Response(compressed).arrayBuffer())),pngChunk('IEND')]);
    return new Uint8Array(await png.arrayBuffer());
}
async function engineZip(m,source,palette){
    const {files,sheet}=compileDesign(m,source);
    files['graphics/tilesets/LabDesign.png']=await indexedSheet(sheet,palette);
    return packOverlay(files);
}
function packOverlay(files){
    const parts=[],directory=[];
    let offset=0;
    for(const [path,value] of Object.entries(files)){
        const data=typeof value==='string'?utf8(value):value,name=utf8(path);
        const common=[20,0,0,0,0,0,0,0,33,0,...little(crc32(data)),...little(data.length),
            ...little(data.length),...little(name.length,2),0,0];
        const header=new Uint8Array([...little(0x04034b50),...common,...name]);
        parts.push(header,data);
        directory.push(new Uint8Array([...little(0x02014b50),20,0,...common,...Array(10).fill(0),...little(offset),...name]));
        offset+=header.length+data.length;
    }
    const n=little(directory.length,2),size=directory.reduce((s,d)=>s+d.length,0);
    const end=new Uint8Array([...little(0x06054b50),0,0,0,0,...n,...n,...little(size),...little(offset),0,0]);
    return new Blob([...parts,...directory,end],{type:'application/zip'});
}
