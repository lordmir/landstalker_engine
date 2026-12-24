// Build a column from top to bottom. First prune patterns that cannot
// reach the foot, then choose among viable patterns using observed counts.
function wallColumn(rules,side,depth,previous,random){
    const rows=Array.from({length:depth},(_,k)=>rules[side+
        (depth===1?'Single':k===0?'Top':k===depth-1?'Bottom':'Middle')]);
    const joins=(above,below)=>above.words[4]===below.words[0]&&above.words[5]===below.words[1];
    const viable=[];
    for(let k=depth-1;k>=0;k--){
        viable[k]=rows[k].filter((p,i)=>
            (!previous||previous[k].next[i]>=2)&&
            (k===depth-1||viable[k+1].some(q=>joins(p,q))));
    }
    const column=[];
    for(let k=0;k<depth;k++){
        const options=viable[k].filter(p=>!k||joins(column[k-1],p));
        if(!options.length)return null;
        const weight=p=>previous?previous[k].next[rows[k].indexOf(p)]:p.count;
        let pick=random()*options.reduce((sum,p)=>sum+weight(p),0);
        column.push(options.find(p=>(pick-=weight(p))<0)??options.at(-1));
    }
    return column;
}

function clearWalls(m){
    for(const c of m.cells)for(const [key,v] of Object.entries(c.overrides))
        if(v.generated===true&&/^(left|right)/.test(key))delete c.overrides[key];
}

function generateWalls(m,rules,seed){
    clearWalls(m);
    let changed=0,skipped=0;
    const random=()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296);
    function fill(run,side,depth){
        if(!run.length)return;
        // Leave a hand-edited run intact, including its unedited neighbours.
        if(run.some(({c})=>Object.keys(c.overrides).some(key=>key.startsWith(side)))){
            skipped+=run.length;
            return;
        }
        let previous=null;
        const columns=[];
        for(const item of run){
            previous=wallColumn(rules,side,depth,previous,random);
            if(!previous){skipped+=run.length;return;}
            columns.push(previous);
        }
        run.forEach(({c,x,y},index)=>{
            const faces=patches(m,x,y,null).filter(p=>p.id.startsWith(side));
            columns[index].forEach((p,k)=>p.words.forEach((w,i)=>{
                const word=tileWord(w), suggested=faces[k].auto[i];
                if(word!==suggested)c.overrides[side+k+':'+i]={word,suggested,generated:true};
            }));
            changed++;
        });
    }
    for(const right of [false,true]){
        const side=right?'right':'left';
        for(let line=0;line<(right?m.width:m.height);line++){
            let run=[],depth=0;
            for(let i=0;i<(right?m.height:m.width);i++){
                const x=right?line:i,y=right?i:line,c=cellAt(m,x,y);
                const g=geometry(m,x,y);
                const d=c.material==='moss'&&walkable(c)&&rimStyles(m,x,y,g.mask)[right?1:2]==='blue'
                    ?g.depths[Number(right)]:0;
                if(run.length&&(depth!==d||run[0].c.z!==c.z)){
                    fill(run,side,depth);
                    run=[];
                }
                depth=d;
                if(d)run.push({x,y,c});
            }
            fill(run,side,depth);
        }
    }
    return {changed,skipped};
}
