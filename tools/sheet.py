"""contact sheet: sheet.py out.png in1.bmp in2.bmp ..."""
import sys
from PIL import Image
im=[Image.open(f).convert('RGB') for f in sys.argv[2:]];n=4;w,h=max(i.width for i in im),max(i.height for i in im)
o=Image.new('RGB',(n*(w+4),((len(im)+n-1)//n)*(h+4)),(90,0,90))
for k,i in enumerate(im):o.paste(i,(k%n*(w+4),k//n*(h+4)))
o.save(sys.argv[1])
