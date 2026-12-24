// Stagger every other column by one tile, following the room's block lattice.
// These samples use no heightmap data, including at the perimeter.
function artworkCells(r) {
    return Array.from({length:Math.ceil((r.rows+1)/2)},(_,y)=>
        Array.from({length:r.width/2},(_,x)=>{
            const u=2*x, v=2*y-((x+r.fg.length-1)&1);
            return {x,y,u,v,valid:v>=0 && v+2<=r.rows};
        }));
}

// Learn families of recurring artwork independently for each visible face.
// Each mask groups pixels by their 8x8 slot, so transparent overlays can
// contribute only the pixels they actually cover.
function faceMask(face) {
    const slots = new Map();
    for (let x=0; x<32; ++x) {
        const inset = Math.floor(Math.abs(x-15.5)/2+0.5);
        if ((face==='left' && x>=16) || (face==='right' && x<16)) continue;
        if (face==='art' && x>=16) continue;
        const top = face==='art' ? 0 : face==='floor' ? inset : 16-inset;
        const end = face==='floor' ? 16-inset : top+16;
        for (let y=top; y<end; ++y) {
            const slot = (y>>3)*4+(x>>3);
            if (!slots.has(slot)) slots.set(slot,[]);
            slots.get(slot).push((y%8)*8+x%8);
        }
    }
    return slots;
}

function materialSampler(pixels) {
    const masks = Object.fromEntries(['art','floor','left','right'].map(f=>[f,faceMask(f)]));
    const cache = new Map();
    function tilePixels(word) {
        if (!word) return null;
        if (!cache.has(word)) {
            const id = parseInt(word.replace(/[HVP]/g,''),16);
            const flip = (word.includes('H')?7:0) | (word.includes('V')?56:0);
            const ink = Array.from({length:64},(_,i)=>pixels.charCodeAt(id*64+(i^flip))>0);
            cache.set(word,{id,ink});
        }
        return cache.get(word);
    }
    return (r,c,face) => {
        if (!c.valid || (face==='floor' && (c.word&0x4000)) || (face==='left' && !(c.delta[7]<0)) ||
                        (face==='right' && !(c.delta[5]<0))) return null;
        const counts = new Map();
        let total=0;
        for (const [slot,indices] of masks[face]) {
            const pos=(c.v+(slot>>2))*r.width+c.u+slot%4;
            const fgWord=r.fgTiles[pos];
            // Priority art may hide the floor. Keep it on vertical faces.
            const fg=face==='floor' && fgWord?.includes('P') ? null : tilePixels(fgWord);
            const bg=tilePixels(r.bgTiles[pos]);
            let front=0, back=0;
            for (const i of indices) {
                if (fg?.ink[i]) front++;
                else if (bg?.ink[i]) back++;
            }
            if (front) counts.set(fg.id,(counts.get(fg.id)||0)+front);
            if (back) counts.set(bg.id,(counts.get(bg.id)||0)+back);
            total+=front+back;
        }
        if (total<128) return null;
        return [...counts].sort(([a],[b])=>a-b);
    };
}

function learnMaterials(rooms,pixels,face) {
    const sample=materialSampler(pixels);
    const signatures=new Map();
    const seen=new Set();
    for (const r of rooms) {
        const unique=!seen.has(r.map);
        seen.add(r.map);
        for (const row of r.cells) for (const c of row) {
            c.material=null;
            const counts=sample(r,c,face);
            if (!counts) continue;
            const key=JSON.stringify(counts);
            if (!signatures.has(key)) signatures.set(key,{counts,uses:[],support:0});
            const s=signatures.get(key);
            s.uses.push({r,c,unique});
            if (unique) s.support++;
        }
    }

    const families=[];
    const byTile=new Map();
    for (const s of [...signatures.values()].sort((a,b)=>b.support-a.support)) {
        // Histogram intersection measured against the entire 256-pixel face.
        const scores=new Map();
        for (const [id,n] of s.counts) for (const [family,m] of byTile.get(id)||[]) {
            scores.set(family,(scores.get(family)||0)+Math.min(m,n));
        }
        let best=null, overlap=0;
        for (const [family,value] of scores) {
            if (value>overlap) { best=family; overlap=value; }
        }
        if (overlap<128) {
            if (s.support<4) continue;
            best={id:families.length+1,counts:s.counts,example:s.uses[0],maps:new Set(),size:0};
            families.push(best);
            overlap=0;
            for (const [id,n] of s.counts) {
                if (!byTile.has(id)) byTile.set(id,new Map());
                byTile.get(id).set(best,n);
                overlap+=n;
            }
        }
        for (const {r,c,unique} of s.uses) {
            c.material={id:best.id,overlap};
            if (unique) {
                best.maps.add(r.map);
                best.size++;
            }
        }
    }
    return families;
}
