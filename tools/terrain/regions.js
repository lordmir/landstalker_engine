// Project terrain in back-to-front order. Each column of a diamond is
// half-open so adjacent cells meet without seams. A nearer floor replaces
// any part of a more distant face hidden behind it.
function terrainRegions(r,pixels) {
    const width=r.width*8, height=r.rows*8;
    const mask=new Uint8Array(width*height);
    const read=roomPixelReader(r,pixels);
    const sides=terrainSides(r).filter(s=>s.kind!=='flat');
    const faces=sides.filter(s=>s.sy>0 && s.delta!==null && s.delta<0);
    const cells=r.terrain.flat().filter(c=>!(c.word&0x4000)).sort((a,b)=>a.x+a.y-b.x-b.y);
    for (const c of cells) {
        const cx=c.u*8+16,cy=c.v*8+8;
        for (const sign of [-1,1]) {
            const next=sign<0?r.terrain[c.y+1]?.[c.x]:r.terrain[c.y][c.x+1];
            const depth=next?16*Math.max(0,c.z-next.z):0;
            for (let i=0;i<16;i++) {
                const x=cx+(sign<0?-1-i:i);
                if (x<0 || x>=width) continue;
                const top=cy-8+(i>>1),bottom=cy+8-(i>>1);
                for (let y=Math.max(0,top);y<Math.min(height,bottom+depth);y++)
                    mask[y*width+x]=y<bottom?1:sign<0?2:3;
            }
        }
    }
    // Above the first projected surface, painted pixels are candidates
    // for independent wall art. Empty gaps and frame extents are unknown.
    for (let x=0;x<width;x++) {
        for (let y=0;y<height;y++) {
            const n=y*width+x;
            if (mask[n]) break;
            if (read(x,y)) mask[n]=4;
        }
    }
    // A blocked neighbour's level need not describe the drawn base.
    // Keep both masks so the unpainted predictions can be inspected.
    const painted=mask.slice();
    let predictedPixels=0, missingPixels=0;
    for (let n=0;n<mask.length;n++) {
        if (mask[n]!==2 && mask[n]!==3) continue;
        predictedPixels++;
        if (!read(n%width,Math.floor(n/width))) {
            painted[n]=0;
            missingPixels++;
        }
    }
    const warps=r.entrances.map(a=>{
        const cells=[];
        for (let i=0;i<a.span;i++) {
            const c=r.terrain[a.c.y+i*a.dy]?.[a.c.x+i*a.dx];
            if (c) cells.push({x:c.x,y:c.y,cx:c.u*8+16,cy:c.v*8+8});
        }
        return {kind:a.kind,target:a.target,cells};
    });
    return {width,height,mask,painted,predictedPixels,missingPixels,faces,blocked:sides.filter(s=>s.kind==='blocked'),warps};
}
