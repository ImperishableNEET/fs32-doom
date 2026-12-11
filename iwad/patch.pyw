"""File picker for a private, offline cartridge. No installation or save discovery."""
from pathlib import Path
import tkinter as tk
from tkinter import filedialog, messagebox
from build import make, build

if __name__ == '__main__':
    root = tk.Tk()
    root.withdraw()
    source = filedialog.askopenfilename(title='Choose a base IWAD', filetypes=[('Base IWAD','*.wad *.iwad')])
    if source:
        wad = Path(source)
        dest = filedialog.askdirectory(title='Where should the private cartridge and player go?')
        if dest:
            folder = Path(dest)
            cart = folder / (wad.stem+'.private.fc32')
            html = folder / (wad.stem+'.private.html')
            try:
                if cart.exists() or html.exists():
                    raise FileExistsError('Output already exists. Choose a different folder.')
                rom, notices = make(wad)
                build(html, rom, notices)
                cart.write_bytes(rom)
                messagebox.showinfo('Field Station 32',f'Open {html.name} to play offline.\n\nBoth outputs contain your game data. Keep them private.')
            except Exception as exc:
                messagebox.showerror('Could not prepare cartridge', str(exc))
    root.destroy()
