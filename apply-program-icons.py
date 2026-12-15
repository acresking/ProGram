from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent
SOURCE = ROOT.parent.parent / 'work' / 'icons' / 'ProGram_Classic_Blue_512px.png'
ART = ROOT / 'Telegram' / 'Resources' / 'art'

with Image.open(SOURCE) as original:
    icon = original.convert('RGBA')
    for size in (16, 32, 48, 64, 128, 256, 512):
        icon.resize((size, size), Image.Resampling.LANCZOS).save(ART / f'icon{size}.png')
    for size in (32, 48, 64, 128, 256, 512):
        half = size // 2
        icon.resize((size, size), Image.Resampling.LANCZOS).save(ART / f'icon{half}@2x.png')
    icon.resize((1024, 1024), Image.Resampling.LANCZOS).save(ART / 'icon512@2x.png')
    icon.resize((1024, 1024), Image.Resampling.LANCZOS).save(ART / 'icon_round512@2x.png')
    icon.save(ART / 'icon256.ico', format='ICO', sizes=[
        (16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)
    ])
