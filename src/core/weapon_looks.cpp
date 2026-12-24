// The mod's own wording, like strings.h; here because it is a table of over a hundred entries.
//
// Each one: what the thing is first, then its most striking parts; only what the picture shows. The
// menus draw the pictures turned, so no "at the top" for a weapon that can be held either way.
// After each, the names of the weapons that show it in game, where they differ from the file's.
#include "core/weapon_looks.h"

#include "core/text.h"

namespace e33::core {

namespace {

struct Look {
    std::string_view texture;  // without "T_UI_"
    std::string_view text;
};

constexpr Look kLooks[] = {
    // ---- Lune: emblems of four matching parts around a centre ----
    {"Lune_Weapon_Angerim", "Four thick spirals of weathered bronze, green with age, coiled around an open ring. Thinner loops curl out behind them."},
    {"Lune_Weapon_Benesim", "A square bronze frame of straight, crossing bars, with a long hollow arrowhead pointing out of each side and a small pyramid stud at the base of each."},  // Benisim
    {"Lune_Weapon_Betelim", "A cross of dark metal whose four arms bend into square, angular spirals. Small pointed beads dangle from three of them: one amber, one blue, one green."},
    {"Lune_Weapon_Boucharim", "Four weathered bronze faces, their chins or brows meeting in the middle. Each wears something different: a tall ridged headdress, an open angular frame, a curling point and a small ring."},  // Chapelim
    {"Lune_Weapon_Braselim", "Four rough, splintered planks nailed into a cross, each painted with red symbols, on top of a thick round brush of dark red bristles."},
    {"Lune_Weapon_Candy", "Sweets. A big pink and white swirled mint in the middle, four coiled candy sticks around it in blue, green, orange and purple stripes, and little round candies in between."},  // Bonbim
    {"Lune_Weapon_Chic", "A calm white marble mask with closed eyes and gold streaks down its cheeks, set in a sunburst of stepped gold rays. Two patterned red ribbons hang from its sides."},  // Esquim
    {"Lune_Weapon_Coralim", "A four-pointed star of fine gold and dark blue lines, crossing and interlaced like a compass rose, with a gold diamond at its heart."},
    {"Lune_Weapon_Default", "Four dark diamond-shaped plates edged in gold, each with smaller diamonds nested inside it, around a small diamond in the centre. Thin gold outlines link them."},  // Lunerim, GDC_Weapon_Lune, Gelerim, Telarim, Milerim
    {"Lune_Weapon_Deminerim", "Four diamond-shaped lamps glowing white in rusty frames, chained to a dark round hub with two rods crossed behind it. Strands of green and red seaweed trail below."},
    {"Lune_Weapon_Elerim", "Four pointed ovals of dark metal, each fringed with bright green leaves and holding a small green gem, around a leafy ring with a gem of its own."},
    {"Lune_Weapon_Lighterim", "A pinwheel of four hooked, claw-like blades around an open ring, dark metal stained blood red towards the tips. Each blade has a smaller hook at its base."},
    {"Lune_Weapon_Painerim", "A dark, rusty ring filled with four curling spirals, with a bright gold loop hooked through each side."},
    {"Lune_Weapon_Potierim", "Delicate gold scrollwork, like wrought iron: four large curls spin outwards, with smaller tendrils curling between them."},
    {"Lune_Weapon_Reacherim", "A gothic cross of slim, dark silver metal. Each arm ends in a sharp point between two curved, crescent-like blades, and a thin circle joins them."},  // Lithelim
    {"Lune_Weapon_Reacherim_2", "A cluster of rusty, interlocking gears of every size, like the inside of a machine, with a white pressure gauge at the edge."},  // Kralim
    {"Lune_Weapon_Redalim", "A round disc blotched in dark red and white, with a hole in the middle, on a ragged-edged circle of pale yellow, like torn parchment."},
    {"Lune_Weapon_Saperim", "A star of thin, thorny metal, bronze gone green. Four long arms end in hollow diamonds, with spikes and small hooks between them around an open ring."},
    {"Lune_Weapon_Scaverim", "A golden sunburst: stepped rays of battered gold around an open centre, the four main ones longer than the rest."},
    {"Lune_Weapon_Simonim", "A star of shattered gold. Four long spikes and four short ones float around a blazing white light, sparks glowing in the cracks and splinters drifting between them."},  // Cleim
    {"Lune_Weapon_Sirenim_1", "Four pale, egg-shaped shells, each with a dark hole in it, among a tangle of thin wooden sticks that cross in the middle."},  // Choralim
    {"Lune_Weapon_Sirenim_2", "A flower of openwork copper petals around a polished red stone. Looped arms reach out from it, and small green beads hang from three of them."},  // Colim
    {"Lune_Weapon_Snowim", "A huge, detailed snowflake of blue-white ice, tinged with purple, with four chunkier ice crystals growing on it."},
    {"Lune_Weapon_Trebuchim", "A broken wooden wheel with four big wooden spoons set around it, their bowls painted with red symbols. A patchwork cloth hangs from the bottom."},
    {"Lune_Weapon_Troubadim", "An eight-sided frame of worn gold, like an openwork window. Four triangles, each with a round hole, point in at a dark disc in the centre."},

    // ---- Maelle: slender swords ----
    {"Maelle_Weapon_BarrierBreaker", "A slim, dull gold sword. Its grip is almost hidden in a large, lopsided guard of angular gold wire, like a tangled maze."},  // Barrier Breaker
    {"Maelle_Weapon_Battlum", "A straight black sword with gold edges and a cupped, gold-trimmed guard set with a diamond. A long piece is missing from one side of its blade."},
    {"Maelle_Weapon_Brulerum", "Something almost alive: a red and green hilt shaped like a heart, with two cut-off tubes and layered, shell-like plates. The narrow blade is twisted like a vine down to a thin point."},
    {"Maelle_Weapon_Candy", "A long cone of frosted white, tapering to a point and wound with a caramel-coloured stripe, like a unicorn's horn. It has a curved hand guard and a round knob on the end of the grip."},  // Licorum
    {"Maelle_Weapon_Chainebum", "A thin grey blade that turns pale teal at both ends. In place of a guard, a cluster of teal crystals sticks out in all directions."},  // Yeverum
    {"Maelle_Weapon_Chalisum", "A long, dark silver sword, spiky and gothic. Two curved, claw-like guards of different sizes sweep out around the grip, and the narrow blade ends in a barbed arrowhead."},  // Chalium
    {"Maelle_Weapon_Chic", "A rapier with a dark, weathered blade. The guard is a gold sunburst around a white marble disc, and a gold ribbon of metal curls down beside the red grip."},  // Esqium
    {"Maelle_Weapon_Clierum", "A slender sword of ornate bronze. The round guard holds an oval that glows like embers, with curling arms either side, and swirls cover the whole blade."},
    {"Maelle_Weapon_Coldum", "A jagged sword that seems to be made entirely of ice, with splinters and icicles bristling backwards along the blade."},
    {"Maelle_Weapon_Default", "A classic gold rapier, with a dark grip, a looping hand guard and a row of small holes down the start of its long, straight blade."},  // Maellum, GDC_Weapon_Maelle, Beselbum, Nibalum
    {"Maelle_Weapon_Duenum", "A steel sword that fades to glowing pink at the tip, with bright pink thorns growing from both sides of the blade. The grip is ribbed, with a plain bronze guard."},
    {"Maelle_Weapon_Facesum", "A slim, dark rapier with a red grip. Fine metal curls surround the start of the blade like lace, and more loop around the hand."},
    {"Maelle_Weapon_Glaisum", "A crude sword that looks grown rather than forged: a rough brown blade, ridged like bark, with a pale, slanted tip and a gnarled, root-like handle."},
    {"Maelle_Weapon_Jarum", "A thin, square-edged bronze spike on a hilt like an old temple ornament: a pierced round vase above a wide, bell-shaped rim."},
    {"Maelle_Weapon_Medalum", "A long, curved, single-edged sword like a katana, dark gold with a row of bright purple dots along the blade, a purple-wrapped grip and a wide, spoked gold guard."},
    {"Maelle_Weapon_Melarum", "A black katana, long and gently curved, with a silver guard, a grip wrapped in white and black, and a long white tassel."},
    {"Maelle_Weapon_Reachum_1", "A shattered black and gold rapier. The blade is in several pieces, with gaps between them, yet they float in line. The guard is a round, dark disc with a gold rim."},  // Lithum
    {"Maelle_Weapon_Reachum_2", "An enormous old screwdriver, with a long, thin shaft, a flat tip and a worn wooden handle."},  // Plenum
    {"Maelle_Weapon_Seashellum", "A pale blade with a ribbon of bright turquoise curling around it from guard to tip, like a wave or a sea plant. The turquoise guard scrolls up at both ends."},  // Seashelum
    {"Maelle_Weapon_Sekarum", "A jointed wooden arm, like a puppet's, stained deeper and deeper red towards the open hand at its tip. The other end is a paintbrush, and a rough board is strapped on as a guard."},
    {"Maelle_Weapon_Sirenum_1", "A giant sewing needle. The guard is a brass thimble, the grip is a spool of red thread, and the pommel is a pincushion's worth of pins."},  // Tissenum
    {"Maelle_Weapon_Sirenum_2", "An elegant gold sword with a long, plain blade. The guard ends in delicate curls, and a thin gold band winds around its bright blue grip."},  // Chantenum
    {"Maelle_Weapon_Stallum", "A sword with a rough blade veined in glowing electric blue, brighter towards the tip, as if it were full of lightning. The guard is a crooked, angular line of gold around a red grip."},  // Stalum
    {"Maelle_Weapon_Veremum", "A black and gold sword built from straight lines: diamond outlines frame the first part of the blade, and the rest is stepped like a tower. An angular bar guards the pink grip."},
    {"Maelle_Weapon_Volesterum", "A giant paintbrush, or perhaps a torch: a long, polished dark wood handle with a tuft of glowing white bristles, shaped like a flame."},

    // ---- Monoco: staffs with something hanging from a hook ----
    {"Monoco_Weapon_Baguette", "A black iron staff, twisted like a lamp bracket. From its hook hangs a burnt baguette on a chain, still glowing orange in the cuts."},  // Baguettaro
    {"Monoco_Weapon_Brumaro", "An explorer's staff. A globe of the world hangs from a large open ring of metal, with a pocket watch dangling inside the ring and a compass set below it."},
    {"Monoco_Weapon_Candy", "A giant pink and white candy cane. From its hook hangs an ice cream cone with a spiralled wafer, dripping pink icing and topped with lollipops."},  // Cannaro
    {"Monoco_Weapon_Chapero", "A staff with a wide, curved head engraved all over with swirling lines. A battered top hat hangs from it, with stern, bearded faces moulded around its sides."},  // Boucharo
    {"Monoco_Weapon_Chic", "A crooked black staff bound in gold and red cloth, topped by a gold sunburst around a white marble disc. A small white marble mask in a diamond-shaped gold frame hangs from one of its rays."},  // Esquiaro
    {"Monoco_Weapon_Chromaro", "A small, twisted tree, pulled up whole: bare roots at one end, thin branches with a few leaves at the other. An old bell overgrown with ivy hangs from it."},
    {"Monoco_Weapon_Default", "A gnarled wooden walking staff, with a large, worn metal bell tied to it by a rope. The bell has a wavy rim."},  // Monocaro, GDC_Weapon_Monoco
    {"Monoco_Weapon_Grandaro", "A straight black and gold staff whose head is made of linked, open squares. A black and gold bell, stepped like a pyramid, hangs from a chain."},
    {"Monoco_Weapon_Joyaro", "A staff of dark, speckled metal with a sharp-cornered head, its inner curve a glowing white crescent. A cage-like lantern holding candles hangs from it."},
    {"Monoco_Weapon_Reacharo_2", "The shape of a staff, in pieces: shards of black rock edged with gold, floating in a line. More shards hang from the hook, forming a broken bell."},  // Fragaro
    {"Monoco_Weapon_Reachearo_1", "A frying pan, hanging from two planks lashed to a rough old branch."},  // Nusaro
    {"Monoco_Weapon_Sidaro", "A heavy, dark green metal staff, turned like a table leg, with a scrolled hook. An ornate round lantern hangs from it on a chain."},
    {"Monoco_Weapon_Sirenaro_1", "A bronze staff that ends in a grey human arm. Between finger and thumb it holds a string of beads, and from that hangs a cracked white mask with a mane of wild red hair."},  // Ballaro
    {"Monoco_Weapon_Sirenaro_2", "A bronze staff with a snake winding up it, its raised body forming the hook. A bronze incense burner with cut-out patterns and red beads hangs from it."},  // Urnaro

    // ---- Sciel: double-ended scythes and polearms ----
    {"Sciel_Weapon_Algueron", "A silver double-ended spear. The two spearheads are openwork, crossed by thin lines like leaded glass, and a hollow diamond marks the middle of the shaft."},
    {"Sciel_Weapon_Blizzon", "A double-ended weapon of jagged blue-white ice. The crooked shaft looks like a frozen branch, and each end is a mass of splinters ending in one long spike."},
    {"Sciel_Weapon_Bourgelon", "A double scythe with two curved black blades at each end, one large and one small. Red gems sit where they join the shaft, and more hang on short chains."},
    {"Sciel_Weapon_Candy", "Two giant sweets joined by a crooked, paper-wrapped stick: a flat, purple and white swirled lollipop at one end, and a round purple one at the other."},  // Sucetton
    {"Sciel_Weapon_Charnon", "A double scythe in black and gold. The curved blades have their centres cut out, and each joins the straight shaft at a cluster of small, open squares."},
    {"Sciel_Weapon_Chation", "A black double scythe with blades like bat wings, ragged and pointed along the edges. Thorns grow from its winding shaft."},
    {"Sciel_Weapon_Chic", "A bent black shaft, wrapped in red and gold at its joints, with a fan of stepped gold bars at each end in place of a blade."},  // Esquion
    {"Sciel_Weapon_Corderon", "A makeshift weapon: a jointed wooden limb with a black knife tied to each end by rope and cloth, among spiky pieces of red wood. Painted boards are strapped to the shaft."},
    {"Sciel_Weapon_Debug", "A baguette."},  // Baguette
    {"Sciel_Weapon_Default", "A double scythe with a black shaft and gold blades. The two ends differ: one blade is straight and angular, like a shard, the other curved like a crescent moon."},  // Scieleson, GDC_Weapon_Sciel
    {"Sciel_Weapon_Direton", "A slender, flowing double scythe, gold inlaid with sparkling mosaic: teal in the curling blades, green and yellow along the winding shaft."},
    {"Sciel_Weapon_Duollison", "A double scythe with one white blade and one black. The shaft looks like a bundle of gilded, charred wood, with thin rings of white light around it."},
    {"Sciel_Weapon_Garganon", "A double scythe grown like a twisted root, in one long S shape. Its brown, pitted blades look like honeycomb, or old horn, with sharp, pale tips."},
    {"Sciel_Weapon_Gobluson", "A rusty iron shaft with a ship's anchor at each end."},
    {"Sciel_Weapon_Hevasson", "Parts of a puppet: a jointed metal rod with a wooden arm at one end and a wooden leg at the other, each with a tuft of dark red feathers or fur."},  // Hevason
    {"Sciel_Weapon_Lusteson", "A black street lamp, with a lit lantern at each end instead of just one."},
    {"Sciel_Weapon_Minason", "A broken double axe: shards of black rock veined with gold, floating apart but still in the shape of a shaft with curved blades at both ends."},
    {"Sciel_Weapon_Moissoson", "A double scythe with broad, curved silver blades, engraved with winding lines and flared at the tips. Blue flowers and green leaves grow along the shaft."},  // Moisson
    {"Sciel_Weapon_Ramasson", "A gold staff with a large curved horn at each end, wrapped in strips of gold cloth. The loose ends flutter from the horns and the shaft."},
    {"Sciel_Weapon_Rangeson", "Two short spears with dark, knife-like blades, linked by chains to the two ends of a wooden staff."},
    {"Sciel_Weapon_Reacheanon_2", "A slender double-ended blade, dark with rough gold edges. The two long, thin blades curve opposite ways from a crooked shaft."},  // Litheson
    {"Sciel_Weapon_Reacheron_1", "Two rusty hand saws joined end to end, with coarse teeth and a wooden handle across each end."},  // Guleson
    {"Sciel_Weapon_Sadon", "A hammer at each end of a broken black shaft, its pieces floating in line. The wide heads are framed in scrolled bronze, with a pointed blade on either side."},
    {"Sciel_Weapon_Sirenon_1", "A primitive double scythe: jagged blades like chipped bone or stone, tied to a wooden shaft that is wrapped from end to end in brown strips."},  // Tisseron
    {"Sciel_Weapon_Sirenon_2", "A double scythe with two huge crescent blades on a thin black shaft. The blades are black, framed in gold and filled with gold leaves and scrolls."},  // Martenon

    // ---- Verso: swords ----
    {"Verso_Weapon_Abyseram", "A sword whose blade is a thin, bright core with broken scraps of dark metal clinging along it, like a spine. A round ring joins it to a twisted wooden grip."},  // Abysseram
    {"Verso_Weapon_Blodam", "A long-handled axe of ivory-white material, crossed by fine gold cracks. The broad, curved head has gold edges, and the shaft darkens to black at the end."},
    {"Verso_Weapon_Candy", "A sword with a blade of lumpy, bright pink candy, sticky-looking and uneven, on a grip wrapped like a sweet."},  // Sucreso
    {"Verso_Weapon_Chevalam", "A long, straight sword with a badly notched blade, mottled black and white with traces of red. The black grip has a small guard of clawed hooks."},
    {"Verso_Weapon_Chic", "A curved black blade with a fan of stepped gold bars all along its back, like the rays of a sun. The grip is wrapped in red."},  // Esquiso
    {"Verso_Weapon_Confuso", "A huge, cleaver-like blade of scratched grey metal, with diamond shapes cut through it and outlined in gold. The grip is wrapped in pale cloth."},
    {"Verso_Weapon_Contorson", "A broad, wavy-edged grey blade, lined like wood grain. Red eyeballs in coiled bronze settings cluster at its base, one more is the pommel, and the guard is lopsided and hooked."},  // Contorso
    {"Verso_Weapon_Corpeso", "A narrow, jagged black blade with ornate gold plates and hooks around its base. The pommel is a crescent moon."},
    {"Verso_Weapon_Crueleram", "A sword made from a ship's anchor, overgrown by the sea: red coral and barnacles around the base, and a curved blade with a scalloped, turquoise edge."},  // Cruleram
    {"Verso_Weapon_Cultam", "A greatsword in the shape of a cross, all of one pale gold, rough and dripping like melted candle wax or carved bone."},
    {"Verso_Weapon_Danseso", "A single long feather, bright coral red, with its quill as the handle."},
    {"Verso_Weapon_Default", "A long, slightly curved, single-edged sword. The blade fades from black to gold, with a bronze guard and a grip bound in grey."},  // Noahram, Verleso, GDC_Weapon_Verso, MitigatedPerfection, Velokan, 03_Weapon_Placeholder
    {"Verso_Weapon_Delaram", "A heavy sword with a chipped, uneven blade that looks soaked in dark red near the hilt, fading to grey. It has a straight black and gold guard and a long, dark grip."},
    {"Verso_Weapon_Demonam", "A jointed wooden arm, like a puppet's, with a dark red hand raised at one end. The other end is a paintbrush, and rough boards are strapped around the middle."},
    {"Verso_Weapon_Dualim", "A slim, curved blade like a katana without a guard, in vivid violet-blue, with a darker, speckled grip."},  // Dualiso
    {"Verso_Weapon_Gaulteram", "A rough, brown blade like a slab of bark or horn, flaring into a broad, pale edge at the end. The handle is a gnarled branch."},
    {"Verso_Weapon_Gesam", "A duelling sword with a dark, wavy blade marbled with ivory. The guard is a long, straight bar with two curled rings, and the grip is ivory too."},
    {"Verso_Weapon_Glaceso", "An axe of jagged ice, blue-white and tinged with pink and red. The head is a burst of icicles, with one very long spike."},
    {"Verso_Weapon_Lanceram", "A straight, flat sword of corroded dark metal, with an open diamond where the guard would be. A brown, withered hand seems to grip it there, its long fingers glowing turquoise."},
    {"Verso_Weapon_Nosaram", "A sword with a blade that ripples like a snake, dark at the hilt and clear blue to the tip. The grip is bound with blue cord."},
    {"Verso_Weapon_Reacheaso", "A broken black sabre edged with gold. The curved blade is in two pieces, with a gap between them, and the hilt is thin and jagged."},  // Liteso
    {"Verso_Weapon_Reacheaso_1", "A massive old pipe wrench, dark and rusty."},  // Tireso
    {"Verso_Weapon_Sakaram", "A sharpened wooden stake. Above the point are two stuffed cloth balls, the larger a patchwork of purple, blue and brown, then a red painted handle that ends in bristles like a paintbrush."},
    {"Verso_Weapon_Seeram", "A broad black blade covered in glowing, pale blue cracks, split into two prongs at the end. Its edges are light blue, and the bronze guard curls in an S shape."},
    {"Verso_Weapon_Simoso", "A massive, wide greatsword of tarnished gold, worn through in places. A pattern of white lines glows down the middle of the blade."},
    {"Verso_Weapon_Sireso_1", "A sword with a green blade patterned with overlapping leaves or feathers, edged in bronze. The hilt is twisted bronze, like a candlestick, and curls into a snail-like spiral."},  // Sireso
    {"Verso_Weapon_Sireso_2", "A broad blade of cracked grey metal, split into two prongs at the end, with a hooked, wavy edge. The bronze guard curls in an S shape."},  // Dreameso
};

}  // namespace

std::string_view weapon_look(std::string_view texture) {
    constexpr std::string_view prefix = "T_UI_";
    if (texture.size() < prefix.size() || !iequals(texture.substr(0, prefix.size()), prefix)) return {};
    texture.remove_prefix(prefix.size());
    for (const Look& l : kLooks)
        if (iequals(l.texture, texture)) return l.text;
    return {};
}

}  // namespace e33::core
