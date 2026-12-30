// Four cells meeting at one vertex, clockwise in screen space.
// At the upper elevation their centres are top, right, bottom, left.
// Bit i marks a cell on the upper side of the step.
function terrainVertices(r) {
    const vertices=[];
    for (let y=0;y+1<r.terrain.length;y++) for (let x=0;x+1<r.terrain[y].length;x++) {
        const a=r.terrain[y][x];
        const cells=[a,r.terrain[y][x+1],r.terrain[y+1][x+1],r.terrain[y+1][x]];
        const heights=cells.map(c=>c.z);
        const z=Math.max(...heights), low=Math.min(...heights);
        if (z===low || heights.some(h=>h!==low && h!==z)) continue;
        const mask=cells.reduce((m,c,i)=>m|(Number(c.z===z)<<i),0);
        if (mask===5 || mask===10 || !cells.some(c=>c.z===z && !(c.word&0x4000))) continue;
        const count=cells.filter(c=>c.z===z).length;
        const kind=['','Convex','Straight','Concave'][count];
        const direction=count===2 ? ({3:'SW',6:'NW',12:'NE',9:'SE'})[mask]
            : ['top','right','bottom','left'][cells.findIndex(c=>(c.z===z)===(count===1))];
        // Bottom tip of the first diamond, lifted to the upper plane.
        const u=a.u, v=a.v-2*(z-a.z);
        if (u<0 || v<0 || u+4>r.width || v+4>r.rows) continue;
        vertices.push({room:r.id,map:r.map,x,y,u,v,mask,kind,direction,drop:z-low});
    }
    return vertices;
}

function vertexWords(r,p,layer,blank) {
    return Array.from({length:16},(_,i)=>{
        const n=(p.v+(i>>2))*r.width+p.u+i%4;
        const w=layer==="bg" ? r.bgTiles[n] : r.fgTiles[n];
        if (!w || blank.has(parseInt(w.replace(/[HVP]/g,""),16))) return "";
        return layer==="bg" || w.includes("P")===(layer==="high") ? w : "";
    });
}

// Equal weight per map, including missing artwork in the denominator.
// A blank can never be proposed as a tile rule.
function vertexAgreement(groups) {
    return Array.from({length:16},(_,i)=>{
        const votes=new Map();
        for (const patches of groups) for (const patch of patches) {
            const w=patch[i];
            if (w) votes.set(w,(votes.get(w)||0)+1/patches.length);
        }
        const [word='',weight=0]=[...votes].sort((a,b)=>b[1]-a[1])[0]||[];
        return {word,share:groups.length?weight/groups.length:0};
    });
}

function transparentTiles(pixels) {
    const blank=new Set();
    for (let i=0;i<pixels.length;i+=64) {
        if (!/[^\x00]/.test(pixels.slice(i,i+64))) blank.add(i/64);
    }
    return blank;
}

// Each walkable cell contributes four directed sides. Project at the
// source elevation, since the two lips of a step have different screen Y.
function terrainSides(r) {
    const sides=[];
    for (const row of r.terrain) for (const c of row) {
        if (c.word&0x4000) continue;
        for (const [dx,dy] of [[0,-1],[1,0],[0,1],[-1,0]]) {
            const other=r.terrain[c.y+dy]?.[c.x+dx];
            const kind=!other?'outside':other.word&0x4000?'blocked':
                other.z>c.z?'rise':other.z<c.z?'drop':'flat';
            sides.push({x:c.x,y:c.y,cx:c.u*8+16,cy:c.v*8+8,sx:dx-dy,sy:dx+dy,
                        kind,delta:other?other.z-c.z:null});
        }
    }
    return sides;
}

function roomPixelReader(r,pixels) {
    const cache=new Map();
    function read(w,i) {
        if (!w) return 0;
        if (!cache.has(w)) {
            const offset=parseInt(w.replace(/[HVP]/g,''),16)*64;
            const flip=(w.includes('H')?7:0)|(w.includes('V')?56:0);
            cache.set(w,Array.from({length:64},(_,n)=>pixels.charCodeAt(offset+(n^flip))));
        }
        return cache.get(w)[i];
    }
    return (x,y)=>{
        if (x<0 || y<0 || x>=r.width*8 || y>=r.rows*8) return null;
        const n=(y>>3)*r.width+(x>>3), i=(y&7)*8+(x&7);
        return read(r.fgTiles[n],i)||read(r.bgTiles[n],i);
    };
}

// Intersect each screen column at the pixel centre. Positive offsets
// move vertically into the upper or lower half of the source diamond.
function sideProfile(s,read,ink) {
    return Array.from({length:16},(_,i)=>{
        const x=s.cx+(s.sx>0?i:-1-i), y=s.cy+Math.floor(s.sy*(8-(i+.5)/2));
        const offsets=[];
        for (let d=-8;d<=8;d++) {
            if (ink.has(read(x,y-s.sy*d))) offsets.push(d);
        }
        return {x,y,offsets};
    });
}

function boundaryStats(sides) {
    const samples=sides.flatMap(s=>s.profile);
    const hits=samples.filter(p=>p.offsets.some(d=>Math.abs(d)<=1)).length;
    const counts=Array(17).fill(0);
    for (const p of samples) for (const d of p.offsets) counts[d+8]++;
    const peak=Math.max(...counts);
    const shift=peak ? counts.indexOf(peak)-8 : 0;
    return {sides:sides.length,total:samples.length,hits,shift,peak};
}

function analyseBoundary(r,pixels) {
    const read=roomPixelReader(r,pixels);
    const ink=new Set();
    r.palette.forEach((rgb,i)=>{
        if (['#4890D8','#004890'].includes(rgb.toUpperCase())) ink.add(i);
    });
    const sides=terrainSides(r);
    for (const s of sides) {
        s.direction=(s.sy<0?'Upper':'Lower')+(s.sx<0?' left':' right');
        s.profile=sideProfile(s,read,ink).filter(p=>read(p.x,p.y)!==null);
    }
    const blocked=sides.filter(s=>s.kind==='blocked');
    const stats={};
    for (const label of ['Upper left','Upper right','Lower left','Lower right']) {
        stats[label]=boundaryStats(blocked.filter(s=>s.direction===label));
    }
    for (const kind of ['blocked','flat','drop','rise','outside']) {
        stats[kind]=boundaryStats(sides.filter(s=>s.kind===kind));
    }
    return {sides,stats,ink:[...ink]};
}
