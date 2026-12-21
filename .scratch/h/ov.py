from PIL import Image
import sys
ref=Image.open('/home/vulto/a15122d0c9b9e8e1d4876cf1d16bd6d9b497eedfa0b6f37981e5de9e0f3f9772.jpg').convert('RGB')
r=Image.open(sys.argv[1]).convert('RGBA')
a=r.split()[3]
red=Image.new('RGBA',r.size,(255,0,0,255)); red.putalpha(a)
ov=ref.convert('RGBA'); ov.alpha_composite(red,(4,4))
# crop option
box=tuple(int(v) for v in sys.argv[3:7]) if len(sys.argv)>6 else None
if box: ov=ov.crop(box); ov=ov.resize((ov.width*2,ov.height*2),Image.LANCZOS)
ov.convert('RGB').save(sys.argv[2])
