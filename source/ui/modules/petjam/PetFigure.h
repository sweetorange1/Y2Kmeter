// Included in the renderer's private namespace. Landmarks are measured on
// the *normalised* 054 cut. Co-ordinates refer to pixels, not scaled bounds.
// No baked-in path to the development asset tree and no generated avatar.
enum class Form { duckling, bill, duck, fry, sprout, bear, ball, mask, rabbit,
                  snake, whiskers, puppy, sumo, octopus, pup, lips, point, bud, bat };
struct Figure
{
    Form form;
    const char* role;
    Point eye1, eye2;
    Point left, right; // shoulders or base of the petiole / tentacle
    Point crown;       // centre of the hairband, including ear clearance
    int belt;          // free scanline on which to balance a bar
    bool profile;
    bool tiny() const { return eye1.y >= 28; }
    bool filaments() const { return form == Form::bat || form == Form::octopus || form == Form::sprout; }
    bool beak() const { return form == Form::duckling || form == Form::fry || form == Form::snake; }
    bool dome() const { return form == Form::ball || form == Form::point || form == Form::bud; }
    bool handsFree() const
    {
        return beak() || dome() || form == Form::mask || form == Form::whiskers || form == Form::lips;
    }
};
const Figure figures[] {
    { Form::duckling, "Hashitamatchi", {19,29},{23,31}, {13,35},{27,35}, {21,26},37,true  },
    { Form::bill,     "Hashizotchi",   {16,16},{26,19}, {12,30},{29,29}, {21,11},32,true  },
    { Form::duck,     "Kuchipatchi",   {17,15},{26,19}, {12,30},{28,29}, {21,11},32,true  },
    { Form::fry,      "Kuchitamatchi", {19,30},{26,31}, {13,35},{28,35}, {21,26},37,true  },
    { Form::sprout,   "Kusatchi",      {18,15},{24,17}, {20,28},{21,27}, {21,11},31,true  },
    { Form::bear,     "Mametchi",      {15,22},{25,22}, {15,31},{26,31}, {20,12},33,false },
    { Form::ball,     "Marutchi",      {17,31},{23,32}, {15,34},{25,34}, {20,27},37,false },
    { Form::mask,     "Masukutchi",    {16,22},{23,22}, {11,29},{29,29}, {19,12},31,false },
    { Form::rabbit,   "Mimitchi",      {13,25},{26,25}, {10,28},{29,28}, {19,16},33,false },
    { Form::snake,    "Nyorotchi",     {19,23},{26,24}, {13,29},{28,29}, {21,19},35,true  },
    { Form::whiskers, "Oyajitchi",     {14,20},{25,21}, { 9,27},{29,27}, {19,15},34,false },
    { Form::puppy,    "Pochitchi",     {14,17},{25,16}, {11,27},{30,27}, {20,11},31,false },
    { Form::sumo,     "Sekitoritchi",  {15,17},{28,17}, {16,26},{27,26}, {21,10},31,false },
    { Form::octopus,  "Takotchi",      {19,26},{26,27}, {17,34},{26,34}, {22,18},36,true  },
    { Form::pup,      "Tamatchi",      {16,28},{23,29}, {14,32},{25,32}, {20,24},36,false },
    { Form::lips,     "Tarakotchi",    {14,17},{23,17}, {10,29},{27,29}, {19,11},32,false },
    { Form::point,    "Tongaritchi",   {17,29},{23,29}, {14,32},{26,32}, {20,23},35,false },
    { Form::bud,      "Tonmarutchi",   {17,33},{23,33}, {14,35},{26,35}, {20,26},37,false },
    { Form::bat,      "Zukitchi",      {13,25},{22,25}, {11,31},{26,31}, {19,17},33,false }
};

const Figure* figureAt (int index)
{
    return juce::isPositiveAndBelow (index, (int) std::size (figures)) ? &figures[index] : nullptr;
}

// On three sheets both authored walk frames have the same grounded
// silhouette after centring. Keep the head, beak, tail and torso unchanged
// and replace just the lower contour with the opposite planted foot.
void passingStep (Canvas& c, Form f)
{
    switch (f)
    {
        case Form::bill:
            c.rect (0,34,40,6,0);
            c.stamp (11,34, { "###o##oooooooooo##o##", "#ooooo##########ooooo#",
                              ".#ooo#..........#oooo#", "..###...........#oooo#",
                              "...............#oooo#.", "................####.." });
            break;
        case Form::mask:
            c.rect (0,34,40,6,0);
            c.stamp (10,34, { ".#oooooooooooooooooo#.", "..#oooooooooooooooo#..",
                              "...##oooooooooooo##...", ".....############...#.",
                              "......#.........#..#..", "....###..........##..." });
            break;
        case Form::lips:
            c.rect (0,33,40,7,0);
            c.stamp (11,33, { ".#ooooooooooooooo#...", "..##oooooooooooo#....",
                              "....##oooooooo##.....", "......########.......",
                              "......#......#.......", ".....#.......#.......",
                              "...###.....###......." });
            break;
        default: break;
    }
}

// Only the waving limb is cut away. Restore the outline where the two
// original outlines were joined. Never edit a walk, collapse or sleep cut.
void freeShoulders (Canvas& c, Form f)
{
    switch (f)
    {
        case Form::bill:
            c.rect (9,28,3,5,0); c.rect (12,28,1,5,black);
            c.rect (24,28,5,4,white); break;
        case Form::duck:
            c.rect (9,27,3,6,0); c.dot (12,27,0); c.dot (12,28,0);
            c.rect (12,29,1,4,black); c.rect (24,27,5,6,white); break;
        case Form::sprout:
            c.rect (12,26,19,5,0);
            c.stamp (20,26, { ".#.", ".#.", ".#.", ".##", "..#" }); break;
        case Form::bear:
            c.rect (10,31,5,4,0); c.rect (15,31,1,4,black); c.rect (16,31,1,4,white);
            c.rect (27,31,5,4,0); c.rect (26,31,1,4,black); c.rect (25,31,1,4,white);
            c.dot (26,34,white); c.dot (27,34,black); break;
        case Form::rabbit:
            c.rect (4,26,5,5,0); c.rect (9,26,1,5,black);
            c.rect (31,26,6,7,0); c.dot (30,26,0); break;
        case Form::puppy:
            c.rect (5,25,5,6,0); c.rect (10,25,1,6,black);
            c.rect (32,24,4,5,0); c.dot (31,24,0); c.dot (31,25,0); break;
        case Form::sumo:
            c.rect (6,20,6,5,0); c.rect (6,22,7,3,0); c.rect (6,23,8,2,0);
            c.rect (6,25,10,3,0); c.rect (28,25,6,2,0); c.rect (29,27,5,3,0);
            c.dot (28,27,black); c.dot (31,30,0); c.dot (30,31,0);
            c.rect (29,24,4,1,0); c.dot (28,24,black); break;
        case Form::pup:
            c.rect (8,30,5,4,0); c.rect (13,30,1,4,black); c.rect (27,32,5,4,0);
            c.dot (26,34,0); break;
        default: break;
    }
}

struct CastPose;
void restFilament (Canvas&, const CastPose&, int);
struct CastPose
{
    const Figure& f;
    bool flip;
    int lift;
    mutable unsigned posed = 0;
    void mark (int side) const { posed |= side < 0 ? 1u : 2u; }
    void finishPose (Canvas& c) const
    {
        if (! f.filaments()) return;
        if ((posed & 1u) == 0) restFilament (c, *this, -1);
        if ((posed & 2u) == 0) restFilament (c, *this, 1);
    }
    Point map (Point p) const { return { flip ? 39 - p.x : p.x, p.y - lift }; }
    Point root (int side) const { return map ((side < 0) != flip ? f.left : f.right); }
    void blink (Canvas& c, bool joy, int look = 0) const
    {
        for (auto eye : { f.eye1, f.eye2 })
        {
            auto p = map (eye);
            if (f.form == Form::bear)
            {
                c.rect (p.x - 2, p.y - 2, 5, 5, white);
                c.rect (p.x - 1, p.y - 3, 3, 7, white);
                c.rect (p.x - 3, p.y - 1, 7, 3, white);
            }
            if (look != 0)
            {
                c.dot (p.x, p.y, white);
                c.dot (p.x + look, p.y, black);
                continue;
            }
            if (joy && ! f.tiny())
                c.stamp (p.x - 1, p.y - 1, { ".#.", "#o#" });
            else c.rect (p.x - 1, p.y, 3, 1, black);
        }
    }
    void headwear (Canvas&, int outfit, bool original = false) const;
    void hold (Canvas&, int side, int u, int y, Grasp, bool lifting = false) const;
    void stretch (Canvas& c, int height) const
    {
        if (f.handsFree()) return;
        for (int side : {-1,1})
        {
            const int y = std::max (root (side).y - 9, height);
            hold (c, side, f.tiny() ? 30 : 34, y, Grasp::palm, f.filaments());
        }
    }
    void relax (Canvas& c, int side) const
    {
        if (f.handsFree() || f.filaments()) return;
        const auto p = root (side);
        if (f.tiny() && f.form != Form::pup) return;
        c.stamp (p.x, p.y - 1, { ".##..","oo#..","ooo#.","ooo#.",".##.." }, side);
    }
};
