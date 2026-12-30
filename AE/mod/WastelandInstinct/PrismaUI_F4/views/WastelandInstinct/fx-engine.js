/* Elemental effect painter from EmberUI, with Fallout looks added. */
(function () {
function rng(s){return function(){s=(s*16807)%2147483647;return s/2147483647}}
function tint(hex,a){var n=parseInt(hex.slice(1),16),m=function(v){return Math.round(255+(v-255)*a)};return 'rgb('+m(n>>16)+','+m(n>>8&255)+','+m(n&255)+')'}
function canvas(w,h){var c=document.createElement('canvas');c.width=w;c.height=h;return c}
/* body: top-to-bottom colours of the letters; glow; how it moves; colour of what moves, as r,g,b. */
var LOOKS={
 fire:{body:['#fff3c4','#ffb43a','#e2500f','#6e1704'],glow:'#ff5a10',move:'flame'},
 frost:{body:['#ffffff','#cfeeff','#79b8e6','#d9f4ff'],glow:'#6fc4ff',move:'frost'},
 shock:{body:['#eef0ff','#a9b2ff','#5a55d6','#8f8cff'],glow:'#8a7bff',move:'arcs'},
 poison:{body:['#d9f27a','#7fbf2c','#356b14','#1f430c'],glow:'#4a9e18',move:'drip'},
 absorb:{body:['#ffc9c9','#d8404f','#7d0f22','#3d0410'],glow:'#d81f3c',move:'drain',col:'255,80,100'},
 drainmp:{body:['#d3e4ff','#4f86e0','#163a8c','#081a48'],glow:'#2f6fe0',move:'drain',col:'110,170,255'},
 drainsp:{body:['#dcffd0','#57b866','#14663a','#063420'],glow:'#2fa85c',move:'drain',col:'130,240,150'},
 soul:{body:['#f3e6ff','#b98cf0','#5b2f9e','#2a1052'],glow:'#9a5cf0',move:'orbit',col:'205,170,255'},
 conjure:{body:['#f6dcff','#c067d8','#6a1d86','#340846'],glow:'#b445d8',move:'orbit',col:'235,140,255'},
 fear:{body:['#d8c9e4','#8d6ca4','#49285e','#251033'],glow:'#5d2a7c',move:'smoke',col:'110,60,140'},
 paralyse:{body:['#fdf8c8','#d8c948','#8a7a14','#4c4206'],glow:'#c9b81e',move:'arcs'},
 heal:{body:['#ffffe6','#f0e58c','#b5a233','#6f6414'],glow:'#e8d85a',move:'rise',col:'255,246,170'},
 sun:{body:['#ffffff','#ffeeb0','#e6b23c','#fff0c0'],glow:'#ffd666',move:'shine',col:'255,244,200'},
 illusion:{body:['#ffe3f2','#f08cc4','#8e3a86','#5fbfc4'],glow:'#e06ab4',move:'shine',col:'255,205,235'},
 alter:{body:['#e0fffb','#6fd8cc','#1f7a74','#0c3f3e'],glow:'#35c4b4',move:'shine',col:'200,255,248'},
 arcane:{body:['#eef6ff','#a8c4f0','#4f6aa8','#263866'],glow:'#7a9ae0',move:'shine',col:'225,238,255'},
 bleed:{body:['#ffd0d0','#d63a3a','#7a0d0d','#3a0505'],glow:'#c01818',move:'drip',drop:['#ffb0b0','#c41f1f','#4a0606','#8c1414','190,30,30']},
 plasma:{body:['#eaffe0','#7dff6a','#1f9e3a','#0c4a1c'],glow:'#35ff55',move:'arcs',bolt:'110,255,120'},
 radiation:{body:['#fbffd0','#d6ef3a','#7d8f0c','#3c4604'],glow:'#c4e614',move:'rise',col:'215,255,60'},
 laser:{body:['#ffe0e0','#ff5a4a','#a81410','#4c0604'],glow:'#ff2a1a',move:'shine',col:'255,120,100'},
 blast:{body:['#fff0d0','#ffa040','#b84a10','#541c04'],glow:'#ff7a18',move:'chaos',noarcs:true,sparks:['255,170,60','255,110,30','255,225,140']},
 chaos:{body:['#ff8a3d','#ffe9b0','#9fe4ff','#8a7bff'],glow:'#c070ff',move:'chaos',across:true}
};
/* o: {fx, text, font, gap, w, h, x, y} for a name, or {fx, bar:[w,h], w, h, x, y} laid over a bar.
   drips adds poison to another effect; power is below 1 when the weapon's charge is running out. */
function make(o){
 var R=rng(o.seed||7),W=o.w,H=o.h,T=0,L=LOOKS[o.fx]||LOOKS.arcane,move=L.move,isBar=!!o.bar;
 var cv=canvas(W,H),g=cv.getContext('2d'),power=1;
 function shape(c,style){
  c.fillStyle=style;
  if(isBar){c.fillRect(o.x,o.y,o.bar[0],o.bar[1]);return;var w=0,h=0,x=0,y=0,n=0;c.beginPath();c.moveTo(x,y+n);c.lineTo(x+n,y);c.lineTo(x+w-n,y);c.lineTo(x+w,y+n);c.lineTo(x+w-n,y+h);c.lineTo(x+n,y+h);c.closePath();c.fill();return}
  c.font=o.font;c.textBaseline='middle';c.textAlign='left';
  for(var i=0,at=o.x;i<o.text.length;i++){var ch=o.text.charAt(i);c.fillText(ch,at,o.y);at+=c.measureText(ch).width+o.gap}
 }
 var mask=canvas(W,H),mg=mask.getContext('2d');shape(mg,'#fff');
 var md=mg.getImageData(0,0,W,H).data,inside=function(x,y){return x>=0&&y>=0&&x<W&&y<H&&md[(y*W+x)*4+3]>110};
 var all=[],top=[],bot=[],edge=[],x,y,i,p,lowY=0,highY=H;
 for(y=0;y<H;y++)for(x=0;x<W;x++)if(inside(x,y)){var up=!inside(x,y-1),down=!inside(x,y+1);all.push([x,y]);if(up)top.push([x,y]);if(down)bot.push([x,y]);if(up||down||!inside(x-1,y)||!inside(x+1,y))edge.push([x,y]);if(y>lowY)lowY=y;if(y<highY)highY=y}
 if(!all.length)return {el:cv,step:function(){}};
 function pick(a){return a[(R()*a.length)|0]}
 /* the letters themselves, painted once */
 var body=canvas(W,H),bg=body.getContext('2d');
 var ramp=L.across?bg.createLinearGradient(o.x,0,W-o.x,0):bg.createLinearGradient(0,highY,0,lowY+1);
 if(isBar)L.body.forEach(function(c,k){ramp.addColorStop(k/(L.body.length-1),c)});
 else{ramp.addColorStop(0,'#ffffff');ramp.addColorStop(.6,'#ffffff');ramp.addColorStop(1,tint(L.body[1],.3))}
 shape(bg,ramp);
 bg.globalCompositeOperation='source-atop';
 function blob(c,x,y,r,col){var q=c.createRadialGradient(x,y,0,x,y,r);q.addColorStop(0,col);q.addColorStop(1,'rgba(0,0,0,0)');c.fillStyle=q;c.fillRect(x-r,y-r,r*2,r*2)}
 if(isBar&&move==='flame')for(i=0;i<all.length/(isBar?140:34);i++){p=pick(all);blob(bg,p[0],p[1],1.5+R()*3,R()<.5?'rgba(40,6,0,.55)':'rgba(255,230,140,.6)')}
 if(isBar&&move==='frost'){for(i=0;i<all.length/(isBar?60:30);i++){p=pick(all);bg.fillStyle='rgba('+(R()<.55?'255,255,255':'40,110,170')+','+(.12+R()*.35)+')';bg.beginPath();bg.moveTo(p[0],p[1]);bg.lineTo(p[0]+R()*9-4,p[1]+R()*9-4);bg.lineTo(p[0]+R()*9-4,p[1]+R()*9-4);bg.fill()}
  for(i=0;i<top.length/3;i++){p=pick(top);blob(bg,p[0],p[1],2+R()*2,'rgba(255,255,255,.9)')}}
 if(isBar&&move==='drip')for(i=0;i<all.length/40;i++){p=pick(all);var r=1+R()*2.5;blob(bg,p[0],p[1],r*1.6,R()<.5?'rgba(10,40,0,.7)':'rgba(200,255,90,.45)')}
 if(isBar&&move==='drain')for(i=0;i<all.length/60;i++){p=pick(all);bg.strokeStyle='rgba(0,0,10,.55)';bg.lineWidth=.7;bg.beginPath();bg.moveTo(p[0],p[1]);bg.quadraticCurveTo(p[0]+R()*14-7,p[1]+R()*14-7,p[0]+R()*18-9,p[1]+R()*18-9);bg.stroke()}
 /* shadow and glow are costly to blur, so each is made once */
 function blurred(colour,blur,dy,times){var c=canvas(W,H),q=c.getContext('2d');q.shadowColor=colour;q.shadowBlur=blur;q.shadowOffsetY=dy;for(var k=0;k<(times||1);k++)q.drawImage(body,0,0);return c}
 var halo=blurred(L.glow,move==='flame'||move==='arcs'?11:9,0,isBar?1:5);
 var rime=null,ice=[],drips=[],bits=[],bolts=[];
 function spaced(a,n,gap){var out=[],k=0;while(out.length<n&&k++<300){var c=pick(a);if(c&&out.every(function(q){return Math.abs(q[0]-c[0])>gap}))out.push(c)}return out}
 var low=bot.filter(function(q){return q[1]>lowY-4});
 if(move==='frost'){
  rime=canvas(W,H);var rg=rime.getContext('2d');rg.lineCap='round';
  var needle=function(x,y,a,l,d){var x2=x+Math.cos(a)*l,y2=y+Math.sin(a)*l;rg.strokeStyle='rgba(225,245,255,'+(.25+.3*d)+')';rg.lineWidth=.3+d*.22;rg.beginPath();rg.moveTo(x,y);rg.lineTo(x2,y2);rg.stroke();
   if(d>0){needle((x+x2)/2,(y+y2)/2,a-1.05,l*.55,d-1);needle((x+x2)/2,(y+y2)/2,a+1.05,l*.55,d-1);needle(x2,y2,a+R()*.5-.25,l*.55,d-1)}};
  for(i=0;i<edge.length/(isBar?8:15);i++){p=pick(edge);var a=inside(p[0],p[1]-2)?(inside(p[0],p[1]+2)?(inside(p[0]-2,p[1])?0:Math.PI):Math.PI/2):-Math.PI/2;needle(p[0],p[1],a+R()-.5,2.5+R()*4,1)}
  ice=spaced(low,isBar?9:10,13).map(function(q){return{x:q[0],y:q[1]-1,l:5+R()*R()*13,w:1.6+R()*1.8}});
 }
 if(move==='drip'||o.drips)drips=spaced(low,isBar?4:6,22).map(function(q){return{x:q[0],y:q[1]-1,t:R(),v:.01+R()*.015,max:7+R()*10}});
 /* flame: heat fed from the tops of the letters and cooled by rising noise, at half size */
 var fw=Math.ceil(W/2),fh=Math.ceil(H/2),heat,fire,fg,img,noise;
 if(move==='flame'){heat=new Float32Array(fw*(fh+2));fire=canvas(fw,fh);fg=fire.getContext('2d');img=fg.createImageData(fw,fh);noise=[];for(i=0;i<4096;i++)noise.push(R())}
 function vn(x,y){var xi=Math.floor(x),yi=Math.floor(y),fx=x-xi,fy=y-yi;function at(a,b){return noise[((b&63)<<6)+(a&63)]}
  var a=at(xi,yi)+(at(xi+1,yi)-at(xi,yi))*fx,b=at(xi,yi+1)+(at(xi+1,yi+1)-at(xi,yi+1))*fx;return a+(b-a)*fy}
 function burn(){
  var k,x,y;
  for(k=0;k<top.length;k++){var q=top[k];if(q[1]<highY+(lowY-highY)*.75)heat[(q[1]>>1)*fw+(q[0]>>1)]=(vn(q[0]*.09+T*.11,T*.23)>.38?.75+R()*.55:.15)*power*(isBar?.78:1)}
  for(y=0;y<fh-1;y++)for(x=1;x<fw-1;x++){var below=(y+1)*fw+x,v=(heat[below-1]+heat[below]*2+heat[below+1]+heat[below+fw])/5;
   v-=(isBar?.05:.075)+.15*Math.pow(vn(x*.22,y*.16+T*.55),2);heat[y*fw+x+(R()<.25?(vn(y*.07,T*.09)>.5?1:-1):0)]=v>0?v:0}
  var d=img.data;for(k=0;k<fw*fh;k++){var h=Math.min(1,heat[k]*1.25),j=k*4;d[j]=Math.min(255,h*620);d[j+1]=Math.max(0,Math.min(255,h*h*330-20));d[j+2]=Math.max(0,h*h*h*h*230-40);d[j+3]=Math.min(255,Math.max(0,h-.05)*330)}
  fg.putImageData(img,0,0);
 }
 function line(pts,w,c){g.strokeStyle=c;g.lineWidth=w;g.beginPath();g.moveTo(pts[0][0],pts[0][1]);for(var k=1;k<pts.length;k++)g.lineTo(pts[k][0],pts[k][1]);g.stroke()}
 function fork(a,b,off){var pts=[a,b];while(off>.8){var n=[pts[0]];for(var k=1;k<pts.length;k++){var u=pts[k-1],v=pts[k],dx=v[0]-u[0],dy=v[1]-u[1],l=Math.sqrt(dx*dx+dy*dy)||1,s=(R()-.5)*off;n.push([(u[0]+v[0])/2-dy/l*s,(u[1]+v[1])/2+dx/l*s],v)}pts=n;off*=.55}return pts}
 function faded(img,a){if(img===halo&&!isBar)a=Math.min(1,a*1.45);g.globalAlpha=a;g.drawImage(img,0,0);g.globalAlpha=1}
 function letters(dim){
  if(isBar){var tint=o.fx==='fire'?0:.7;if(tint)faded(body,tint)}
 }
 function arcs(rate){
  if(T%3===0){bolts=[];if(R()<rate){var a=pick(edge),z=pick(edge),k=0;while((Math.abs(a[0]-z[0])>40||Math.abs(a[0]-z[0])<12)&&k++<40)z=pick(edge);
   bolts.push(fork([a[0]+R()*4-2,a[1]+R()*6-3],[z[0]+R()*4-2,z[1]+R()*6-3],20))}}
 }
 function drawBolts(){g.lineJoin='round';g.lineCap='round';var warm=o.fx==='paralyse',bc=L.bolt;
  bolts.forEach(function(q){line(q,2.6,bc?'rgba('+bc+',.35)':warm?'rgba(230,210,60,.3)':'rgba(125,100,255,.35)');line(q,1.5,bc?'rgba('+bc+',.95)':warm?'rgba(255,245,160,.9)':'rgba(195,205,255,.85)');line(q,.7,'#fff')})}
 function glint(e,col){e.a+=.09;if(e.a>=1)return false;var s=Math.sin(e.a*Math.PI)*6.5;blob(g,e.x,e.y,s,'rgba('+col+',.8)');line([[e.x-s,e.y],[e.x+s,e.y]],.5,'#fff');line([[e.x,e.y-s],[e.x,e.y+s]],.5,'#fff');return true}
 function dripping(){
  drips.forEach(function(d){d.t+=d.v;if(d.t>=1.35){d.t=0;d.max=7+R()*10}var k=Math.min(1,d.t),len=d.max*k*k,r=1+1.6*k;
   function drop(x,y,r,s){var q=g.createRadialGradient(x-r*.35,y-r*.45,0,x,y,r*1.15);var dc=L.drop||['#eaffb0','#86c92e','#234d0c','#4f8c1c','120,200,40'];q.addColorStop(0,dc[0]);q.addColorStop(.35,dc[1]);q.addColorStop(1,dc[2]);g.fillStyle=q;g.beginPath();g.ellipse(x,y,r,r*s,0,0,7);g.fill()}
   if(d.t<1){g.fillStyle=(L.drop||[0,0,0,'#4f8c1c'])[3];g.beginPath();g.moveTo(d.x-2.4,d.y);g.quadraticCurveTo(d.x-.4,d.y+len*.5,d.x-.5,d.y+len);g.lineTo(d.x+.5,d.y+len);g.quadraticCurveTo(d.x+.4,d.y+len*.5,d.x+2.4,d.y);g.fill();drop(d.x,d.y+len,r,1.25)}
   else{var f=(d.t-1)/.35;g.globalAlpha=1-f;drop(d.x,d.y+d.max+f*f*14,2.3,1.4);g.globalAlpha=1}})
 }
 function step(){
  T++;g.globalCompositeOperation='source-over';g.clearRect(0,0,W,H);
  var e,k,dim=power<1&&R()<.2?.55:1;
  if(move==='flame'){burn();faded(halo,.3*power);g.globalAlpha=isBar?.65:1;g.drawImage(fire,0,0,fw*2,fh*2);g.globalAlpha=1;letters(dim);
   g.globalCompositeOperation='lighter';g.globalAlpha=.1;g.drawImage(fire,0,3,fw*2,fh*2);g.globalAlpha=1;
   if(R()<.12*power){p=pick(top);bits.push({x:p[0],y:p[1],vx:R()-.5,vy:-.6-R(),a:1})}
   bits=bits.filter(function(e){e.vx+=(R()-.5)*.35;e.x+=e.vx;e.y+=e.vy;e.a-=.04;if(e.a<=0||e.y<0)return false;g.fillStyle='rgba(255,'+(120+(e.a*130|0))+',60,'+e.a+')';g.fillRect(e.x,e.y,1.8,2.4);return true})}
  else if(move==='frost'){
   if(R()<.15)bits.push({x:R()*W,y:highY+R()*(lowY-highY),r:5+R()*8,vx:.15+R()*.3,a:0,mist:true});
   if(R()<.05){p=pick(edge);bits.push({x:p[0],y:p[1],a:0})}
   faded(halo,.35*power);letters(dim);faded(rime,.55*power);
   ice.forEach(function(c){var q=g.createLinearGradient(c.x,c.y,c.x,c.y+c.l);q.addColorStop(0,'rgba(235,250,255,.95)');q.addColorStop(.6,'rgba(150,205,245,.75)');q.addColorStop(1,'rgba(220,245,255,.9)');g.fillStyle=q;g.beginPath();g.moveTo(c.x-c.w,c.y);g.quadraticCurveTo(c.x-c.w*.25,c.y+c.l*.45,c.x,c.y+c.l);g.quadraticCurveTo(c.x+c.w*.45,c.y+c.l*.4,c.x+c.w,c.y);g.fill()});
   bits=bits.filter(function(e){if(!e.mist)return glint(e,'255,255,255');e.x+=e.vx;e.y+=.16;e.a+=.03;blob(g,e.x,e.y,e.r,'rgba(190,225,255,'+(.1*Math.sin(Math.min(Math.PI,e.a*2)))+')');return e.a<1.6&&e.x<W+10})}
  else if(move==='arcs'){arcs(.75);var flash=bolts.length&&T%3===0;faded(halo,(flash?.6:.35)*power);letters(dim);
   g.globalCompositeOperation='lighter';drawBolts()}
  else if(move==='drip'){
   if(R()<.1){p=pick(top);bits.push({x:p[0],y:p[1],a:0,r:3+R()*4})}
   bits=bits.filter(function(e){e.a+=.025;e.y-=.35;e.x+=Math.sin(e.a*9+e.r)*.35;blob(g,e.x,e.y,e.r+e.a*7,'rgba('+(L.drop?L.drop[4]:'120,200,40')+','+(.13*Math.sin(Math.min(1,e.a)*Math.PI))+')');return e.a<1});
   faded(halo,.3);letters(dim)}
  else if(move==='drain'){
   if(bits.length<(isBar?18:14)){p=pick(edge);bits.push({tx:p[0],ty:p[1],an:R()*6.28,rd:14+R()*18,a:0,v:.022+R()*.03,h:[]})}
   var beat=Math.pow(Math.max(0,Math.sin(T*.26)),6);faded(halo,(.3+.25*beat)*power);letters(dim);g.globalCompositeOperation='lighter';g.lineCap='round';
   bits=bits.filter(function(e){e.a+=e.v;var k=1-e.a,an=e.an+e.a*2.6,x=e.tx+Math.cos(an)*e.rd*k*1.5,y=e.ty+Math.sin(an)*e.rd*k*.7;e.h.push([x,y]);if(e.h.length>6)e.h.shift();for(var j=1;j<e.h.length;j++)line([e.h[j-1],e.h[j]],.2+j*.11,'rgba('+L.col+','+(j*.09*Math.min(1,e.a*3))+')');return e.a<1})}
  else if(move==='rise'||move==='orbit'||move==='smoke'){
   if(bits.length<(move==='smoke'?7:10)&&R()<.35){p=pick(move==='rise'?top:all);bits.push({x:p[0],y:p[1],an:R()*6.28,a:0,v:.02+R()*.02})}
   var soft=move==='smoke';
   var paint=function(){bits.forEach(function(e){var glow=Math.sin(Math.min(1,e.a)*Math.PI),x=e.x,y=e.y;
     if(move==='orbit'){x+=Math.cos(e.an+e.a*7)*9;y+=Math.sin(e.an+e.a*7)*5}else{y-=e.a*(soft?16:14);x+=Math.sin(e.an+e.a*6)*3}
     if(soft)blob(g,x,y,5+e.a*6,'rgba('+L.col+','+(.3*glow)+')');else{blob(g,x,y,5,'rgba('+L.col+','+(.75*glow)+')');g.fillStyle='rgba(255,255,255,'+(.8*glow)+')';g.fillRect(x-1,y-1,2,2)}})};
   bits=bits.filter(function(e){e.a+=e.v;return e.a<1});
   faded(halo,(.3+.1*Math.sin(T*.12))*power);if(soft){paint();letters(dim)}else{letters(dim);g.globalCompositeOperation='lighter';paint()}}
  else if(move==='shine'){
   faded(halo,(.3+.12*Math.sin(T*.12))*power);letters(dim);
   var at=((T*4)%(W*1.8))-W*.3;g.globalCompositeOperation='source-atop';
   var sweep=g.createLinearGradient(at-22,0,at+22,8);sweep.addColorStop(0,'rgba('+L.col+',0)');sweep.addColorStop(.5,'rgba('+L.col+',.75)');sweep.addColorStop(1,'rgba('+L.col+',0)');
   if(!isBar){g.save();g.beginPath();g.rect(0,highY,W,lowY-highY+1);g.clip();g.fillStyle=sweep;g.fillRect(at-24,highY,48,lowY-highY+1);g.restore()}
   g.globalCompositeOperation='lighter';if(isBar){g.fillStyle=sweep;g.fillRect(at-24,o.y,48,o.bar[1])}
   if(R()<.08){p=pick(edge);bits.push({x:p[0],y:p[1],a:0})}
   bits=bits.filter(function(e){return glint(e,L.col)})}
  else if(move==='chaos'){
   arcs(L.noarcs?0:.18);faded(halo,.35*power);letters(dim);
   if(R()<.22){p=pick(top);bits.push({x:p[0],y:p[1],vy:-.5-R()*.6,a:1,c:(L.sparks||['255,150,50','150,225,255','170,150,255'])[(R()*3)|0]})}
   g.globalCompositeOperation='lighter';drawBolts();
   bits=bits.filter(function(e){e.y+=e.vy;e.x+=(R()-.5)*.6;e.a-=.04;if(e.a<=0)return false;blob(g,e.x,e.y,2.6,'rgba('+e.c+','+e.a+')');return true})}
  g.globalCompositeOperation='source-over';
  if(drips.length)dripping();
 }
 for(i=0;i<24;i++)step();
 return {el:cv,step:step,power:function(v){power=v}};
}

  /* Legendary and damage-type words in the weapon's name. English names only, as in EmberUI. */
  var NAMES = [
    [/incendiary|flamer|molotov/i, "fire"], [/freez|cryo/i, "frost"], [/electrif|tesla|shock/i, "shock"],
    [/poison/i, "poison"], [/wounding|ripper/i, "bleed"], [/lifegiving/i, "absorb"], [/relentless/i, "drainmp"],
    [/crippling/i, "drainsp"], [/plasma/i, "plasma"], [/irradiat|gamma|radium/i, "radiation"],
    [/explosive|fat man|launcher/i, "blast"], [/two shot/i, "conjure"], [/v\.?a\.?t\.?s/i, "soul"],
    [/nocturnal/i, "fear"], [/staggering/i, "paralyse"], [/lucky/i, "heal"], [/slayer|hunter's|exterminator|assassin|troubleshooter|mutant/i, "sun"],
    [/quickdraw/i, "illusion"], [/penetrating/i, "alter"], [/furious/i, "chaos"], [/laser/i, "laser"],
    [/kremvh|deliverer|spray n|lorenzo|overseer's guardian/i, "arcane"]
  ];
  function lookFor(text) {
    for (var i = 0; i < NAMES.length; i++) if (NAMES[i][0].test(text)) return NAMES[i][1];
    return "";
  }
window.ScintillaFx = { make: make, looks: Object.keys(LOOKS), lookFor: lookFor };
})();
