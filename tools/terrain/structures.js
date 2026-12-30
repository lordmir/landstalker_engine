// In the block lattice, (+1,+1) is straight down. Advancing either
// coordinate separately follows one of the two isometric wall directions.
function wallRuns(r) {
    const rows=r.bg.length, cols=r.bg[0].length;
    const depth=new Map(), strips=new Map(), runs=[];
    for (let y=0;y<rows;y++) for (let x=0;x<cols;x++) {
        if (!r.bg[y][x]) continue;
        if (!depth.has(x-y)) depth.set(x-y,y);
        if (y-depth.get(x-y)>3) continue;
        const ids=[0,1,2].map(k=>r.bg[y+k]?.[x+k]);
        if (ids.every(Boolean)) strips.set(y*cols+x,ids.join(','));
    }
    for (const [dx,dy] of [[0,1],[1,0]]) {
        const get=(x,y)=>x<0||x>=cols||y<0||y>=rows?undefined:strips.get(y*cols+x);
        for (const key of strips.keys()) {
            const x=key%cols,y=Math.floor(key/cols);
            const at=i=>get(x+i*dx,y+i*dy);
            for (let period=1;period<=4;period++) {
                if (at(-1) && at(-1)===at(period-1)) continue;
                if (!Array.from({length:period},(_,i)=>at(i)).every(Boolean)) break;
                let length=period;
                while (at(length) && at(length)===at(length-period)) length++;
                if (length<Math.max(3,2*period)) continue;
                runs.push({x,y,dx,dy,length,period,pattern:Array.from({length:period},(_,i)=>at(i))});
                break;
            }
        }
    }
    return runs.sort((a,b)=>b.length-a.length||a.period-b.period);
}

// Use the source end once per warp, even for wide passages. Anchor at the
// first cell so the 8-pixel tile grid stays aligned. View more of the wall
// above NE/NW thresholds and more below SE/SW thresholds.
function warpPatterns(r) {
    const result=[], seen=new Set();
    for (const warp of r.warps) {
        const reverse=warp.direction==='reverse' && Number(warp.target.slice(4))===r.id;
        const src=reverse?warp.destination:warp.source;
        const x=src.x-12, y=src.y-12;
        const c=r.terrain[y]?.[x];
        if (!c || seen.has(x+','+y)) continue;
        seen.add(x+','+y);
        const type=c.word&63, {width,height}=warp.size;
        const kind=({1:'NE',2:'SE',3:'SW',4:'NW',5:'Stairs',6:'Door',8:'Pad',9:'Exit NW',
                     13:'Exit NE',38:'Locked SE',39:'Locked SW'})[type]||'Type '+type;
        const span=height===1?width:width===1?height:1;
        const u=c.u-1+(type===4?-2:type===1?2:0)+(height===1?1:-1)*(span-1);
        const v=c.v-([1,4].includes(type)?7:[2,3,38,39].includes(type)?1:3);
        const tiles=[];
        for (let j=v;j<v+8;j++) for (let i=u;i<u+6;i++) {
            const p=j*r.width+i;
            tiles.push(i<0||i>=r.width||j<0||j>=r.rows?null:[r.bgTiles[p],r.fgTiles[p]]);
        }
        const fixed=r.doors.some(d=>d.x===x && d.y===y);
        result.push({r,c,u,v,tiles,kind,fixed,span,dx:Number(height===1),dy:Number(height!==1),target:warp.target,group:[type,warp.type,width,height].join('/')});
    }
    return result;
}

// Blank-on-both-sides carries no evidence. A clipped part of the window
// is unknown. Count exact agreement on the pair of layer words per slot.
function compareWarps(a,b) {
    let total=0, equal=0;
    for (let i=0;i<a.tiles.length;i++) {
        const p=a.tiles[i], q=b.tiles[i];
        if (!p || !q || !(p[0]||p[1]||q[0]||q[1])) continue;
        total++;
        if (p[0]===q[0] && p[1]===q[1]) equal++;
    }
    return {total,equal,score:total?equal/total:0};
}

function warpMatches(a,all) {
    const seen=new Set();
    return all.filter(b=>b.r.map!==a.r.map && a.group===b.group)
        .map(b=>({b,...compareWarps(a,b)})).filter(m=>m.total>=12)
        .sort((p,q)=>q.score-p.score||q.equal-p.equal)
        .filter(({b})=>{
            if (seen.has(b.r.map)) return false;
            seen.add(b.r.map);
            return true;
        });
}
