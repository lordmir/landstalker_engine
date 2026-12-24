// EntityPlacement.cpp IsSpriteHighPriority, for Nigel (size 8) on the
// floor. Group the 256 subcell positions by their four initial probes.
const sightProbes=[];
const sightGroups=(()=>{
    const groups=new Map();
    function probe(x,y,shift){
        const u=x+shift,v=y+shift;
        let i=sightProbes.findIndex(p=>p[0]===u&&p[1]===v);
        if(i<0)i=sightProbes.push([u,v])-1;
        return i;
    }
    for(let y=0;y<16;y++)for(let x=0;x<16;x++){
        const a=Number(x>8),b=Number(y>8);
        let d=[1,1];
        if(x>y)d=[1,x===8&&y===7?0:-1];
        if(y>x)d=[y===8&&x===7?0:-1,1];
        const rays=[probe(1,0,a),probe(1,1,a*b),probe(0,1,b),probe(...d,a||b)];
        const key=rays.join(',');
        if(!groups.has(key))groups.set(key,{rays,points:[]});
        groups.get(key).points.push(16*y+x);
    }
    return [...groups.values()];
})();

function findOverlaps(m){
    const cells=new Map(),tiles=new Map();
    m.cells.forEach((c,index)=>{
        if(!walkable(c))return;
        const x=index%m.width,y=Math.floor(index/m.width);
        const hits=sightProbes.map(([dx,dy])=>{
            let rise=0;
            for(let step=0;step<12&&c.z+step<15;step++){
                const front=cellAt(m,x+dx+step,y+dy+step);
                if(solid(front))rise=Math.max(rise,front.z-c.z-step);
            }
            return rise;
        });
        if(!hits.some(Boolean))return;
        const points=new Uint8Array(256);
        let count=0;
        for(const group of sightGroups)if(group.rays.some(i=>hits[i])){
            count+=group.points.length;
            for(const i of group.points)points[i]=1;
        }
        cells.set(index,{points,count});
        // Tile selection is an estimate, separate from the engine test.
        // Project each centre ray's rise into two tile rows per level.
        // A side ray covers half the diamond, a diagonal spans both.
        const u=2*(x-y),v=x+y-2*c.z;
        for(const [dx,dy] of [[1,0],[1,1],[0,1]]){
            const rise=hits[sightProbes.findIndex(p=>p[0]===dx&&p[1]===dy)];
            if(!rise)continue;
            for(let a=u+(dy?0:2);a<u+(dx?4:2);a++){
                for(let b=v+dx+dy-2*rise;b<=v+1;b++){
                    const key=a+','+b;
                    if(!tiles.has(key))tiles.set(key,{u:a,v:b,cells:[]});
                    const owners=tiles.get(key).cells;
                    if(owners.at(-1)!==index)owners.push(index);
                }
            }
        }
    });
    return {cells,tiles};
}

function referencePriority(ref){
    const [left,top]=ref.offset,tiles=new Map();
    ref.planes.fg.forEach((row,j)=>row.forEach((w,i)=>{
        if(!w.endsWith('P')||!parseInt(w,16))return;
        const u=i-2*(ref.rows-1-left+top),v=j-24+left+top;
        tiles.set(u+','+v,{u,v});
    }));
    return tiles;
}
