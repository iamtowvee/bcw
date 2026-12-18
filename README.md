# BloomClipWindow (BCW)



# Building

**Download libs**
- raysan5/raylib@6.2

**Command**

```bash
gcc main.c src\app\app.c src\app\cp_rec.c src\sys\sys.c -o out/bcw.exe -IF:/__TOOLS__/raylib/include -LF:/__TOOLS__/raylib/lib -lraylib -lgdi32 -lwinmm -lopengl32 -lole32 -luser32
```

Replace `F:/__TOOLS__/raylib/include` to real path raylib's `include` folder

Replace `F:/__TOOLS__/raylib/lib` to real path raylib's `lib` folder
