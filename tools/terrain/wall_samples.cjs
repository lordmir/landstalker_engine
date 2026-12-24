// Keep only intact, visible 16x16 bands. Store the sloping columns
// straightened, so matching never includes the neighbouring floor.
module.exports=function extract(r,m,composite){
    const grid=footprints(m,true),bands=[];
    const [left,top]=r.offset;
    for(let y=0;y<m.height;y++) for(let x=0;x<m.width;x++){
        const c=cellAt(m,x,y);
        if(!solid(c)||!walkable(c)) continue;
        const {depths}=geometry(m,x,y);
        for(const p of patches(m,x,y)){
            if(p.id==='top') continue;
            const side=p.u?1:0,k=Number(p.id.slice(side?5:4));
            const u=2*(x-y)+p.u,v=x+y-2*c.z+p.v;
            const a=u+2*(r.rows-1-left+top),b=v+24-left-top;
            const pixels=Array(256),tiles=[],planes=[[],[]];
            let n=0;
            for(let i=0;i<6;i++){
                const dx=i%2,dy=i>>1,t=grid.get([u+dx,v+dy].join(','));
                const bg=r.planes.bg[b+dy]?.[a+dx],fg=r.planes.fg[b+dy]?.[a+dx];
                if(bg===undefined) continue;
                const colors=composite(bg,fg);
                tiles.push(colors);
                planes[0].push(bg||'0000');planes[1].push(fg||'0000');
                for(let j=0;j<64;j++){
                    const owner=t.owners[j];
                    if(owner?.x!==x||owner.y!==y||owner.id!==p.id) continue;
                    const col=8*dx+j%8,row=8*dy+(j>>3)-Math.ceil((side?15-col:col)/2);
                    pixels[row*16+col]=colors[j];
                    n++;
                }
            }
            if(n===256&&pixels.join('').length===256)
                bands.push({room:r.id,style:r.style,x,y,z:c.z,side,k,tiles,planes,depth:depths[side],a,b,pixels:pixels.join('')});
        }
    }
    return bands;
};
