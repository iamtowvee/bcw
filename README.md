# BloomClipWindow (BCW)

A Windows program that adds an enhanced clipboard.

How BloomClipWindow is better than the standard Windows clipboard:
- 

# Building

**Download libs**
- [raysan5/raylib@6.2](https://github.com/raysan5/raylib)

**Command**

```bash
gcc main.c src\app\app.c src\app\cp_rec.c src\sys\sys.c bcw.res -o out/bcw.exe -IF:/__TOOLS__/raylib/include -LF:/__TOOLS__/raylib/lib -lraylib -lgdi32 -lwinmm -lopengl32 -lole32 -luser32 -ladvapi32 -lshell32 -mwindows
```

Replace `F:/__TOOLS__/raylib/include` to real path raylib's `include` folder

Replace `F:/__TOOLS__/raylib/lib` to real path raylib's `lib` folder
