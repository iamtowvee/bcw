# BloomClipWindow (BCW)

A Windows program that adds an enhanced clipboard.

#### How BloomClipWindow is better than the standard Windows clipboard:
- More obvious highlighting of "Pinned"
- Unlimited note history
- There is a built-in note editor
- You can create a note directly from the menu
- Also supports images
- Has various pop-up window settings
- It is open source with a permissive license.
- And much more

# License

Distributed under MIT License

[License File](https://github.com/iamtowvee/BloomClipWindow/blob/main/LICENSE)

# Building

**Download libs**
- [raysan5/raylib@6.2](https://github.com/raysan5/raylib)

**Command**

```bash
gcc main.c src\app\app.c src\app\cp_rec.c src\sys\sys.c bcw.res -o out/bcw.exe -IF:/__TOOLS__/raylib/include -LF:/__TOOLS__/raylib/lib -lraylib -lgdi32 -lwinmm -lopengl32 -lole32 -luser32 -ladvapi32 -lshell32 -mwindows
```

Replace `F:/__TOOLS__/raylib/include` to real path raylib's `include` folder

Replace `F:/__TOOLS__/raylib/lib` to real path raylib's `lib` folder
