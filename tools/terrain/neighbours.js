// A screen tile can intersect two half-diamonds, a lip and a wall,
// or several overlapping cells. Resolve ownership before looking at art.
function footprints(m,retain=false){
    const grid=new Map();
    const order=m.cells.map((_,i)=>[i%m.width,Math.floor(i/m.width)]);
    order.sort(([x,y],[a,b])=>x+y-a-b);
    for(const [x,y] of order){
        const c=cellAt(m,x,y);
        if(!solid(c)) continue;
        const {mask,depths}=geometry(m,x,y);
        for(const p of patches(m,x,y)) p.words.forEach((w,i)=>{
            const a=p.u+i%p.cols,b=p.v+Math.floor(i/p.cols);
            const u=2*(x-y)+a,v=x+y-2*c.z+b,key=u+','+v;
            const side=p.id.startsWith('right')?1:0,k=Number(p.id.slice(side?5:4));
            const top=p.id==='top';
            const band=top?'T':(side?'R':'L')+(k===0?'t':'')+(k===depths[side]-1?'b':'');
            const part={id:p.id,slot:band+i,mask,top,x,y,material:c.material,edited:!!c.overrides[p.id+':'+i]};
            if(!grid.has(key)) grid.set(key,{u,v,owners:Array(64).fill(null)});
            const t=grid.get(key);
            for(let j=0;j<64;j++) if(containsPixel(p,a*8+j%8,b*8+(j>>3))) t.owners[j]=part;
        });
    }
    for(const t of grid.values()){
        const parts=[...new Set(t.owners)];
        t.full=!parts.includes(null);
        const real=parts.filter(Boolean);
        t.locked=real.some(p=>p.edited||p.material!=='moss');
        t.group=!real.some(p=>p.top)?'Wall':real.some(p=>!p.top)?'Lip':
            real.some(p=>p.mask)?'Rim':'Floor';
        t.simple=parts.map(p=>p?.slot??'-').join('/');
        t.detail=parts.map(p=>p?p.slot+':'+p.mask:'-').join('/');
        t.local=parts.map(p=>{
            if(!p) return "-";
            const i=Number(p.slot.slice(-1));
            const relevant=p.top?[12,13,11,3,12,14,7,3][i]:p.slot[0]==="L"?4:2;
            return p.slot+":"+(p.mask&relevant);
        }).join("/");
        t.cells=real.map(p=>[p.x,p.y]);
        if(!retain) delete t.owners;
    }
    return grid;
}
