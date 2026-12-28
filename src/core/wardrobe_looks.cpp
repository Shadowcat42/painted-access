// The mod's own wording, like strings.h and weapon_looks.cpp; here because it is a long table.
//
// Outfits are written from the menu pictures (T_UI_<character>_Skin_*), which show the front, from the
// head to the thighs. Hair is from the pictures (T_UI_<character>_Hair_*) and, for what's at the back,
// from the hair models. Left and right are the character's own. After each, the name the game shows.
#include "core/wardrobe_looks.h"

#include "core/text.h"

namespace e33::core {

namespace {

struct Look {
    std::string_view item;
    std::string_view text;
};

constexpr Look kLooks[] = {
    // ---- Gustave: outfits ----
    {"SkinGustave_Default", "The black Expedition uniform: a long open coat with a short cape, silver piping, and the Expedition's emblem in gold on the right shoulder. Under it, a purple waistcoat and a dark scarf. Straps cross the chest, a gold band wraps the left arm, and a small lantern hangs from the cape. His metal left forearm shows."},  // Expedition
    {"SkinGustave_Default_Red", "The Expedition uniform in deep crimson: a long open coat with a short cape and the Expedition's emblem in gold on the right shoulder, crimson trousers, and a black waistcoat and scarf. Straps cross the chest, a gold band wraps the left arm, and a small lantern hangs from the cape."},  // Crimson Uniform
    {"SkinGustave_Pure", "The Expedition uniform in white and gold: a long white coat with quilted gold lapels, a short cape with the Expedition's emblem, and a white scarf, waistcoat, trousers and glove. Straps cross the chest, and a small lantern hangs from the cape."},  // Pure
    {"SkinGustave_Civil", "A loose white shirt, open halfway down the chest, tucked into plain black trousers with a belt."},  // Civilian
    {"SkinGustave_LumiereSuit", "A smart royal blue three-piece suit with a long jacket, silver edging, a white shirt and a blue tie."},  // Lumière Suit
    {"SkinGustave_Chic", "A black tailcoat over a grey shirt with a white collar and a pinstriped black waistcoat with gold buttons. Fine geometric embroidery covers the forearms, and gold chains hang at the throat."},  // Chic
    {"SkinGustave_Baguette", "A white T-shirt with thin black stripes, black braces and black trousers with a belt. A red and white checked cloth, knotted across the chest, holds a baguette on the back. His metal left forearm shows."},  // Baguette
    {"SkinGustave_Bikini", "An old-fashioned one-piece bathing suit, sleeveless, with thick blue and white stripes, down to the thighs. His metal left forearm shows."},  // Swimsuit
    {"SkinGustave_FlowerSuit", "A short white parade jacket with gold braid, chains and shoulder guards, over a red cravat and a red sash. A big red rose sits on the left shoulder. White trousers and dark tails behind."},  // Flower Suit
    {"SkinGustave_Gommage", "The Flower Suit in mourning colours: a short dark grey parade jacket with gold braid, chains and shoulder guards, a white cravat and sash, and a white rose on the left shoulder. Dark trousers."},  // Gommage
    {"SkinGustave_Esquie", "Gold brocade, like a Renaissance prince. Huge puffed sleeves in three tiers end in cuffs of stacked gold rings. More rings circle the neck above a gold sunburst, and purple sashes with gold symbols cross the chest and waist, over a long split skirt. His metal left forearm shows."},  // Esquie
    {"SkinGustave_Osquio", "The Esquie outfit in shimmering purple and turquoise, with white sashes covered in black symbols. The rings at the neck and right wrist are dark metal bristling with spikes, and crystal horns stick up from the shoulders. His metal left forearm shows."},  // Osquio
    {"SkinGustave_Potatoe_Bag", "A bulky padded suit like a patchwork training dummy: stuffed squares of blue, purple, red, green and brown cloth joined with big zigzag stitches. Ropes tie the chest, waist and wrists, and frayed grey cloth hangs off the shoulders."},  // Sakapatate
    {"SkinGustave_Clair", "Pearly white, trimmed in gold. A collar of long, overlapping plates like feathers fans over the shoulders and rises into a wing on the right one. Below it, a laced white tunic, white trousers with cords looped at the hip, black gloves with frilled cuffs, and a short, see-through cape patterned like stained glass."},  // Clair
    {"SkinGustave_Obscur", "The Clair outfit in black. A collar of long, overlapping plates like feathers fans over the shoulders and rises into a wing on the right one. The plates gleam like dark metal. Below, a laced black tunic, black trousers with brown cords looped at the hip, frilled cuffs, black gloves and a short black cape."},  // Obscur
    {"SkinGustave_MirrorRenoir", "A black three-piece suit with a long jacket, white shirt and black tie. The cloth is worn, and split by thin cracks that show gold."},  // Renoir's Suit
    {"SkinGustave_RealRenoir", "A brown pinstriped waistcoat fastened with a watch chain, over a crumpled white shirt with rolled-up sleeves, and dark brown trousers. Everything is worn, stained and streaked with gold. His metal left forearm shows."},  // Renoir
    {"SkinGustave_Visage", "Grotesque dark metal armour, sculpted out of human faces and covered in swirling lines. Two faces sit on the breastplate, one above the other, with screaming mouths beside them. The huge ridged shoulder plates are faces too. Dark red cloth hangs below the waist and behind."},  // Visages
    // ---- Lune: outfits ----
    {"SkinLune_Default", "The black Expedition uniform: a long open coat with quilted lapels, silver piping and a short cape with gold embroidery on the right shoulder. Under it, a fitted charcoal waistcoat with a yellow collar over a high-necked white shirt, and a round pendant. Vials are strapped to the belt. The left arm is bare, showing its tattoo of fine lines, with a gold band at the top."},  // Expedition
    {"SkinLune_Pure", "The Expedition uniform in white and gold: a long white coat with quilted gold lapels and gold embroidery, a fitted white waistcoat and a round pendant. Vials are strapped to the white belt, and the tattooed left arm is bare."},  // Pure
    {"SkinLune_Civil", "A white Victorian blouse with a high lace collar, a deep ruffle edged in lace around the chest, and full sleeves gathered into long, tight cuffs. High-waisted black trousers."},  // Civilian
    {"SkinLune_CivilianSkirt", "A black short-sleeved blouse with tiny dots, buttoned up to the collar, and a full dusty brown skirt with a high waist."},  // Skirt
    {"SkinLune_Chic", "A daring black evening dress. A cropped, long-sleeved top splits down the front below a collar of long gold rays, thin straps cross the bare midriff, and the draped skirt is slit up the left side. A long strip of black cloth trails behind."},  // Chic
    {"SkinLune_Baguette", "A sleeveless white top with thin black stripes, a red neckerchief, black braces and high-waisted black trousers. A red and white checked cloth, knotted across the chest, holds a baguette on the back."},  // Baguette
    {"SkinLune_BikiniA", "A vintage two-piece in white with thin black stripes: a halter top, and a high-waisted bottom with a matching belt."},  // Swimsuit I; the picture is named BikiniB
    {"SkinLune_BikiniB", "An old-fashioned one-piece bathing suit like a long tank top, with thick dark red and white stripes."},  // Swimsuit II; the picture is named BikiniA
    {"SkinLune_FlowerSuit", "A short white parade jacket with short sleeves, gold braid and chains, over a red cravat and a red sash, with a big red rose on the left shoulder. White shorts edged in red over fishnet tights, long white fingerless gloves, and dark tails behind."},  // Flower Suit
    {"SkinLune_Gommage", "The Flower Suit in mourning colours: a short dark grey parade jacket with gold braid, chains and shoulder guards, a white cravat and sash, and a white rose on the left shoulder. Shorts edged in white over fishnet tights, and long grey fingerless gloves."},  // Gommage
    {"SkinLune_Esquie", "A Renaissance gown in gold and purple brocade. Huge puffed sleeves in three tiers end in cuffs of stacked gold rings, more rings circle the neck above a gold sunburst, and a wide purple sash wraps the waist above a full, striped skirt."},  // Esquie
    {"SkinLune_Osquio", "The Esquie gown in shimmering purple and turquoise, with a white sash covered in black symbols. The rings at the neck and wrists are dark metal, bristling with long spikes."},  // Osquio
    {"SkinLune_Potatoe_Bag", "A bulky padded suit like a patchwork training dummy: stuffed squares of blue, purple, red, green and brown cloth joined with big zigzag stitches. The sleeves balloon out, and a rope belt holds bundles of grey rags at the hips."},  // Sakapatate
    {"SkinLune_Clea", "A cream pinstriped shirt with rolled-up sleeves, open at the neck and spattered with brown stains, under dark braces. The full navy skirt is marbled with swirls of bronze paint."},  // Clea
    {"SkinLune_Danseuse", "A glowing dress that looks painted on: swirls of icy blue, white and pink like marbled paint, running down the arms into deep red and violet hands. A dark, see-through veil with bright white edges drapes from the shoulders."},  // Danseuse
    {"SkinLune_Sirene", "Green and gold, with short puffed sleeves in ribbed green cloth. Pale gold fabric crosses over the chest and ties in a big bow at the back, a huge bronze flower buckle sits at the waist, and a dark red skirt wraps around the hips."},  // Sirène
    // ---- Maelle: outfits ----
    {"SkinMaelle_Default", "The black Expedition uniform, cut short: a high-collared jacket with silver piping that fastens to one side, over a purple striped top. The Expedition's emblem is in gold on the right shoulder, a gold band wraps the left arm, and a small gold brooch sits on the chest. Black trousers, and a long fingerless glove on the right hand."},  // Expedition
    {"SkinMaelle_Pure", "The Expedition uniform in white and gold: a short, high-collared white jacket that fastens to one side, over a white and gold striped top. The Expedition's emblem is in gold on the right shoulder and a gold band wraps the left arm. White trousers, and a long white glove on the right hand."},  // Pure
    {"SkinMaelle_Lumiere", "A white long-sleeved top with thin black stripes, a red neckerchief, black braces and loose, pleated black trousers."},  // Lumière
    {"SkinMaelle_CivilianLumiere", "A rust brown waistcoat and trousers over a white blouse with full sleeves and a pointed lace collar."},  // Civilian; the picture also shows a white cap, which the outfit's model doesn't have
    {"SkinMaelle_CivilianSkirt", "A cream short-sleeved blouse with small black dots, buttoned up to a pointed collar, and a full, high-waisted dark red skirt."},  // Skirt
    {"SkinMaelle_Chic", "A tuxedo: a short black jacket with fine geometric embroidery on the forearms, a pointed black waistcoat, a white shirt, a red bow tie, and high-waisted black trousers. A small square brooch is pinned to the lapel."},  // Chic
    {"SkinMaelle_Baguette", "A white long-sleeved top with thin black stripes, a red neckerchief, black braces and pleated black trousers. A red and white checked cloth, knotted across the chest, holds a baguette on the back."},  // Baguette
    {"SkinMaelle_Bikini", "A vintage mustard yellow swimsuit in one piece, straight across the top with a folded edge, held by thin straps around the neck."},  // Swimsuit
    {"SkinMaelle_ActeIII", "A soft white blouse with full sleeves, lace cuffs and a high collar, with layers of ruffles down the front. A wide, buttoned black waistband, black trousers with pointed flaps at the hips, and black fingerless gloves."},  // Real Maelle
    {"SkinMaelle_Alicia", "A severe black leather coat, creased and patterned with faint geometric lines. It has a gathered high neck and closes diagonally across the body, edged in silver and belted at the waist, with black gloves."},  // Painted Me
    {"SkinMaelle_FlowerSuit", "A short white parade jacket with short sleeves, gold braid and chains, over a red cravat and a red sash, with a big red rose on the left shoulder. White shorts edged in red, long white fingerless gloves, and dark tails behind."},  // Flower Suit
    {"SkinMaelle_Gommage", "The Flower Suit in mourning colours: a short dark grey parade jacket with gold braid, chains and shoulder guards, a white cravat and sash, and a white rose on the left shoulder. Shorts edged in white, and long grey fingerless gloves."},  // Gommage
    {"SkinMaelle_Esquie", "A Renaissance gown in gold and purple brocade. Huge puffed sleeves in three tiers end in cuffs of stacked gold rings, more rings circle the neck above a gold sunburst, and a wide purple sash wraps the waist above a skirt of layered ruffles."},  // Esquie
    {"SkinMaelle_Osquio", "The Esquie gown in shimmering purple and turquoise, with a white sash covered in black symbols. The rings at the neck and wrists are dark metal, bristling with long spikes. The skirt is layered in ruffles."},  // Osquio
    {"SkinMaelle_Potatoe_Bag", "A bulky padded suit like a patchwork training dummy: stuffed squares of blue, purple, red, green and brown cloth joined with big zigzag stitches. The sleeves balloon out, and a rope belt holds bundles of grey rags at the hips."},  // Sakapatate
    {"SkinMaelle_Clea", "A cream pinstriped shirt with rolled-up sleeves, open at the neck and spattered with brown stains, under dark braces. The full navy skirt is marbled with swirls of bronze paint."},  // Clea
    {"SkinMaelle_Clair", "Pearly white, trimmed in gold. A collar of long, overlapping plates like feathers fans over the shoulders and rises into a wing on the left one. Below it, a laced white tunic, white trousers with cords looped at the hip, black gloves with frilled cuffs, and a short, see-through cape patterned like stained glass."},  // Clair
    {"SkinMaelle_Obscur", "The Clair outfit in black. A collar of long, overlapping plates like feathers fans over the shoulders and rises into a wing on the left one. The plates gleam like dark metal. Below, a laced black tunic, black trousers with brown cords looped at the hip, frilled cuffs, black gloves and a short black cape."},  // Obscur
    // ---- Monoco: outfits. His body is wood, jointed like a puppet's, and his mane hangs over the chest ----
    {"SkinMonoco_Default", "No shirt, just grey fur and carved wooden arms. A belt of wooden planks, painted with white symbols, holds strips of green cloth and brown leather, hanging chains and two curled horns. A chain crosses the chest, and ropes and gold bands wrap the forearms."},  // Expedition
    {"SkinMonoco_Pure", "The Expedition outfit in black and gold: darker fur, a belt of black planks with gold symbols, and strips of gold cloth and leather hanging below, between chains and two curled horns. Gold bands and ropes wrap the black wooden arms."},  // Pure
    {"SkinMonoco_Civilian", "A crisp white suit: a white waistcoat and jacket in one, with wide lapels and sleeves rolled up over the wooden forearms, white trousers and a white tie."},  // Civilian
    {"SkinMonoco_Lumiere", "A black suit with wide lapels and white stitching, the sleeves rolled up over the wooden forearms, with a white shirt and a red tie."},  // Lumière
    {"SkinMonoco_Chic", "A black tailcoat over a grey shirt and a pointed black waistcoat with gold buttons. Fine geometric embroidery covers the forearms."},  // Chic
    {"SkinMonoco_Baguette", "A white T-shirt with thin black stripes, black braces and black trousers. A red and white checked cloth, knotted across the chest, holds a baguette on the back, and the carved wooden arms are bare."},  // Baguette
    {"SkinMonoco_Bikini", "Tiny red swimming briefs, a red strap across the chest, and nothing else but the carved wooden body, painted with white symbols and hung with cords."},  // Swimsuit
    {"SkinMonoco_FlowerSuit", "A short white parade jacket with short sleeves, gold braid and chains, over a red cravat and sash. Bunches of red roses cover both shoulders. White trousers, and red and black tails behind."},  // Flower Suit
    {"SkinMonoco_Gommage", "The Flower Suit in mourning colours: a short dark grey parade jacket with gold braid and chains, a white cravat and sash, and bunches of white roses on both shoulders. Dark trousers and pale tails."},  // Gommage
    {"SkinMonoco_Esquie", "Gold brocade with huge puffed sleeves in three tiers and cuffs of stacked gold rings, over full purple and gold striped trousers. A round, pale face like Esquie's is the buckle of the purple sash, and another hangs on the mane in a gold sunburst."},  // Esquie
    {"SkinMonoco_Osquio", "The Esquie outfit in shimmering purple and turquoise, with white sashes covered in black symbols. The pale faces on the sash and the mane are scowling, ringed with dark spikes, and so are the cuffs."},  // Osquio
    // ---- Sciel: outfits. Her neck and chest have a tattoo of fine geometric lines, which open collars show ----
    {"SkinSciel_Default", "The black Expedition uniform, cropped above a bare midriff: a short jacket with a wide quilted lapel, and a cape on the right shoulder with the Expedition's emblem in gold. Under it, a purple top. A belt crosses the chest, gold cloth is wound around the ribs and hips, and beaded bracelets stack up one wrist. Black trousers and a long fingerless glove. The open collar shows the geometric tattoo on her neck and chest."},  // Expedition
    {"SkinSciel_Pure", "The Expedition uniform in white and gold, cropped above a bare midriff: a short white jacket with a wide quilted gold lapel, and a cape on the right shoulder with the Expedition's emblem. Gold cloth is wound around the ribs and hips, with white trousers and a long white fingerless glove."},  // Pure
    {"SkinSciel_Civil", "A white Victorian blouse with a high lace collar, a deep ruffle edged in lace around the chest, and full sleeves gathered into long, tight cuffs. High-waisted black trousers."},  // Civilian
    {"SkinSciel_CivilianSkirt", "A cream short-sleeved blouse with small black dots, buttoned up to a pointed collar, and a full, high-waisted dark red skirt."},  // Skirt
    {"SkinSciel_Chic", "A daring black evening dress. A cropped, long-sleeved top splits down the front below a collar of long gold rays, thin straps cross the bare midriff, and the draped skirt is slit up the left side. A long strip of black cloth trails behind."},  // Chic
    {"SkinSciel_Baguette", "A sleeveless white top with thin black stripes, a red neckerchief, black braces and high-waisted black trousers. A red and white checked cloth, knotted across the chest, holds a baguette on the back."},  // Baguette
    {"SkinSciel_BikiniA", "A vintage two-piece in white with thin black stripes: a halter top, and high-waisted shorts with a matching belt."},  // Swimsuit I; the picture is named Bikini2
    {"SkinSciel_BikiniB", "An old-fashioned one-piece bathing suit like a tank top, with thick dark red and white stripes and a low, round neck."},  // Swimsuit II; the picture is named Bikini
    {"SkinSciel_FlowerSuit", "A short white parade jacket with short sleeves, gold braid and chains, over a red cravat and a red sash, with a big red rose on the left shoulder. White shorts edged in red over fishnet tights, long white fingerless gloves, and dark tails behind."},  // Flower Suit
    {"SkinSciel_Gommage", "The Flower Suit in mourning colours: a short dark grey parade jacket with gold braid, chains and shoulder guards, a white cravat and sash, and a white rose on the left shoulder. Shorts edged in white over fishnet tights, and long grey fingerless gloves."},  // Gommage
    {"SkinSciel_Esquie", "A Renaissance gown in gold and purple brocade. Huge puffed sleeves in three tiers end in cuffs of stacked gold rings, more rings circle the neck above a gold sunburst, and a wide purple sash wraps the waist above a full, striped skirt."},  // Esquie
    {"SkinSciel_Osquio", "The Esquie gown in shimmering purple and turquoise, with a white sash covered in black symbols. The rings at the neck and wrists are dark metal, bristling with long spikes."},  // Osquio
    {"SkinSciel_Potatoe_Bag", "A bulky padded suit like a patchwork training dummy: stuffed squares of blue, purple, red, green and brown cloth joined with big zigzag stitches. The sleeves balloon out, and a rope belt holds bundles of grey rags at the hips."},  // Sakapatate
    {"SkinSciel_Clea", "A cream pinstriped shirt with rolled-up sleeves, open at the neck and spattered with brown stains, under dark braces. The full navy skirt is marbled with swirls of bronze paint."},  // Clea
    {"SkinSciel_Danseuse", "A glowing dress that looks painted on: swirls of icy blue, white and pink like marbled paint, running down the arms into deep red and violet hands. A dark, see-through veil with bright white edges drapes from the shoulders."},  // Danseuse
    {"SkinSciel_Sirene", "Green and gold, with short puffed sleeves in ribbed green cloth. Pale gold fabric crosses over the chest and ties in a big bow at the back, a huge bronze flower buckle sits at the waist, and a dark red skirt wraps around the hips."},  // Sirène
    // ---- Verso: outfits ----
    {"SkinVerso_Default", "A battered black Expedition coat with silver piping, wrapped across the body over an open grey shirt. A short cape trimmed with grey fur hangs from the right shoulder, held by a square buckle and gold cords. Purple cloth and heavy belts wrap the waist, with a rolled bundle hanging at the hip, and the forearms are bandaged. A gold band wraps the left arm."},  // Expedition
    {"SkinVerso_NoArmBand", "A battered black Expedition coat with silver piping, wrapped across the body over an open grey shirt. A short cape trimmed with grey fur hangs from the right shoulder, held by a square buckle and gold cords. Purple cloth and heavy belts wrap the waist, with a rolled bundle hanging at the hip, and the forearms are bandaged. No armband."},  // Verso; it shares the Expedition's picture, but its body hides the Verso_Armband material
    {"SkinVerso_Simple", "The Expedition coat without its cape and fur: battered black with silver piping, wrapped across the body over an open grey shirt, with gold cords on the chest and a gold band on the left arm. Purple cloth and heavy belts wrap the waist, with a rolled bundle at the hip."},  // Simple
    {"SkinVerso_Pure", "The Expedition coat in white and gold: battered white cloth with quilted gold lapels, a short ragged cape trimmed with fur, gold cords, gold cloth and white belts around the waist, and bandaged forearms. A gold band wraps the left arm."},  // Pure
    {"SkinVerso_Pelerin", "Charred and still burning. A torn black cloak is draped around the neck and shoulders, and beneath it the black clothes look like burnt wood, split by cracks that glow orange and red. Embers scatter from the cloak and the bark-like bracers."},  // Pèlerin
    {"SkinVerso_Civil", "A loose white shirt, open halfway down the chest, tucked into plain black trousers with a belt."},  // Civilian
    {"SkinVerso_Chic", "A black tailcoat over a grey shirt with a white collar and a pinstriped black waistcoat with gold buttons. Fine geometric embroidery covers the forearms, and gold chains hang at the throat."},  // Chic
    {"SkinVerso_Baguette", "A white T-shirt with thin black stripes, black braces and black trousers with a belt. A red and white checked cloth, knotted across the chest, holds a baguette on the back."},  // Baguette
    {"SkinVerso_BikiniA", "An old-fashioned one-piece bathing suit, sleeveless, with thick blue and white stripes, down to the thighs."},  // Swimsuit I; the picture is named BikiniB
    {"SkinVerso_BikiniB", "Short, tight swimming trunks with black and white stripes and a rope belt. No shirt."},  // Swimsuit II; the picture is named BikiniA
    {"SkinVerso_FlowerSuit", "A short white parade jacket with gold braid, chains and shoulder guards, over a red cravat and a red sash. A big red rose sits on the left shoulder. White trousers and dark tails behind."},  // Flower Suit
    {"SkinVerso_Gommage", "The Flower Suit in mourning colours: a short dark grey parade jacket with gold braid, chains and shoulder guards, a white cravat and sash, and a white rose on the left shoulder. Dark trousers."},  // Gommage
    {"SkinVerso_Esquie", "Gold brocade, like a Renaissance prince. Huge puffed sleeves in three tiers end in cuffs of stacked gold rings. More rings circle the neck above a gold sunburst, and purple sashes with gold symbols cross the chest and waist, over a long split skirt."},  // Esquie
    {"SkinVerso_Osquio", "The Esquie outfit in shimmering purple and turquoise, with white sashes covered in black symbols. The rings at the neck and wrists are dark metal bristling with spikes, and crystal horns stick up from the shoulders."},  // Osquio
    {"SkinVerso_Potatoe_Bag", "A bulky padded suit like a patchwork training dummy: stuffed squares of blue, purple, red, green and brown cloth joined with big zigzag stitches. Ropes tie the chest, waist and wrists, and frayed grey cloth hangs off the shoulders."},  // Sakapatate
    {"SkinVerso_Clair", "Pearly white, trimmed in gold. A collar of long, overlapping plates like feathers fans over the shoulders and rises into a wing on the right one. Below it, a laced white tunic, white trousers with cords looped at the hip, black gloves with frilled cuffs, and a short, see-through cape patterned like stained glass."},  // Clair
    {"SkinVerso_Obscur", "The Clair outfit in black. A collar of long, overlapping plates like feathers fans over the shoulders and rises into a wing on the right one. The plates gleam like dark metal. Below, a laced black tunic, black trousers with brown cords looped at the hip, frilled cuffs, black gloves and a short black cape."},  // Obscur
    {"SkinVerso_Mirror", "A black three-piece suit with a long jacket, white shirt and black tie. The cloth is worn, and split by thin cracks that show gold."},  // Renoir's Suit
    {"SkinVerso_RealRenoir", "A brown pinstriped waistcoat fastened with a watch chain, over a crumpled white shirt with rolled-up sleeves, and dark brown trousers. Everything is worn, stained and streaked with gold."},  // Renoir
    {"SkinVerso_Visage", "Grotesque dark metal armour, sculpted out of human faces and covered in swirling lines. Two faces sit on the breastplate, one above the other, with screaming mouths beside them. The huge ridged shoulder plates are faces too. Dark red cloth hangs below the waist and behind."},  // Visages
    // ---- Alicia: her outfit and hair are Real Maelle's models ----
    {"SkinAlicia_Default", "A soft white blouse with full sleeves, lace cuffs and a high collar, with layers of ruffles down the front. A wide, buttoned black waistband, black trousers with pointed flaps at the hips, and black fingerless gloves."},  // Alicia
    // ---- Gustave: hair ----
    {"FaceGustave_Default", "Short, thick, wavy brown hair, parted near the middle and swept back off the forehead, curling at the nape. A moustache and a short beard, as with all his haircuts."},  // Gustave
    {"FaceGustave_Default_WhiteVersion", "His usual short, wavy hair, turned silver grey. The moustache and beard stay brown."},  // Expedition White
    {"FaceGustave_Noah", "A little tidier than his usual cut: short, thick brown hair parted in the middle, with loose waves falling onto the forehead, brushing the tops of the ears."},  // Short
    {"FaceGustave_Bald", "Shaved completely bald, keeping the moustache and short beard."},  // Bald
    {"FaceGustave_Bun", "Brown hair combed to one side in a smooth wave over the forehead and gathered into a small, neat bun low at the back of the head."},  // Bun
    {"FaceGustave_BunBraid", "Brown hair pulled up into a messy knot at the top of the back of the head. Loose strands hang over the forehead and temples, and a thin braid dangles at the nape."},  // Bun Braid
    {"FaceGustave_Charming", "Wavy brown hair down to the bottom of the neck, parted at one side and swept across the forehead."},  // Charming; Verso's cut
    {"FaceGustave_Anniversary", "Long, wavy brown hair down to the shoulders, parted at one side, with one side falling across the brow."},  // Anniversary
    {"FaceGustave_Curly", "A mop of tight, light brown curls that tumbles over the forehead, short at the neck."},  // Curly
    {"FaceGustave_Renoir", "Thick brown hair to the nape, parted at one side. A big, loose sweep falls across the forehead, with one strand hanging down over the nose."},  // Renoir
    {"FaceGustave_Simon", "Extremely long ash grey hair, parted in the middle, with waves framing the face. It streams down the back to the hips."},  // Simon
    {"FaceGustave_Chic", "A tall black silk top hat over wavy brown hair down to the bottom of the neck."},  // Chic
    {"FaceGustave_Baguette", "A red beret, tilted to one side over his usual short brown waves, and small round black sunglasses with gold frames."},  // Baguette
    {"FaceGustave_Flowers", "His short brown waves, swept back off the forehead, with a red rose tucked behind the right ear."},  // Flowers
    {"FaceGustave_Gestral", "A gestral's brush. A dented metal headband circles the forehead, and the brown hair is pulled up through a metal ring on top of the head, bursting out above it like the bristles of a giant paintbrush."},  // Gestral
    {"FaceGustave_Esquie", "A shaggy brown mullet: a choppy, short fringe, cropped around the ears and long down the neck. A spiky cuff curls around one ear."},  // Esquie
    {"FaceGustave_Osquio", "A shaggy mullet streaked black and crimson, with a choppy, short fringe and long hair down the neck. A spiky cuff curls around one ear, and smudged black makeup runs around the eyes."},  // Osquio
    // ---- Lune: hair ----
    {"FaceLune_Default", "Loose, wavy black hair that brushes the shoulders, parted in the middle and flicking out at the ends. A few strands fall across the face, and a tiny braid runs back from the parting on one side."},  // Lune
    {"FaceLune_HalfPonytail", "Loose, wavy black hair that brushes the shoulders, parted in the middle and flicking out at the ends. A few strands fall across the face, and a tiny braid runs back from the parting on one side. Some of the hair at the back is tied up high in a short, wavy ponytail."},  // Half Ponytail; the game shows the default's picture; written from the hair model
    {"FaceLune_Default_WhiteVer", "Her usual loose, wavy, shoulder-length hair, in silvery white."},  // Rebellious White
    {"FaceLune_Artist_s_One", "Long, loose black hair, almost straight, parted in the middle and swept back off the face, falling well down the back."},  // Artist
    {"FaceLune_Bald", "Shaved completely bald. It shows off her smoky eye makeup, and the small dark marks trailing down beside her left eye."},  // Bald
    {"FaceLune_Braid", "A thick, straight fringe down to the eyebrows, with a wavy lock left loose at each side of the face. The rest of the black hair is gathered low into one long, chunky braid down the back."},  // Braid
    {"FaceLune_Clea", "Very long, straight black hair with a soft fringe, held back by a wide black headband. It turns wavy down the back."},  // Clea
    {"FaceLune_DoubleBraid", "Parted in the middle, with a braid running back along each side of the head. The braids meet low at the back in a long, loose ponytail of black hair, and a few strands fall around the face."},  // Double Braid
    {"FaceLune_DoubleBun", "Two messy black buns, one high on each side of the head like little ears. Short, choppy strands hang loose around the face, and pins with a dangling green drop decorate the buns."},  // Double Bun
    {"FaceLune_DoubleBun_Long", "Two messy black buns, one high on each side of the head like little ears, with the rest of the hair falling long and wavy over the shoulders and down the back. A dangling pin decorates the buns."},  // Long Double Bun
    {"FaceLune_Frenchbob", "A smooth, rounded black bob that ends at the jaw, with a straight fringe over the forehead."},  // French Bob
    {"FaceLune_Short", "Short, straight black hair cut in a line at the jaw, parted at one side. One side is tucked behind the ear and the other hangs over the cheek."},  // Short
    {"FaceLune_Simon", "Extremely long, straight ash grey hair, down to the hips. Shorter layers frame the face, and stray strands float out behind."},  // Simon
    {"FaceLune_Voluminous", "A big, bouncy cloud of tight black curls down to the shoulders, parted at one side."},  // Voluminous
    {"FaceLune_Anniversary", "Shaggy black hair past the shoulders, cut in long, feathery layers that flick outwards, with a wispy fringe down to the eyes."},  // Anniversary
    {"FaceLune_MessyBun", "A wispy fringe, with long strands loose at the sides. The rest of the black hair is pulled back into a low, messy bun, with a loose tail spilling out of it and ribbons trailing."},  // Messy Bun
    {"FaceLune_Ponytail", "Black hair swept back into a long, thick ponytail, tied high at the back, with loose strands falling around the face."},  // Ponytail
    {"FaceLune_Wavy", "Parted at one side and swept back from the face, the black hair falls past the shoulders in long, polished waves that end in thick curls, like an old film star's."},  // Wavy
    {"FaceLune_Baguette", "A red beret on her usual loose black waves, and big red sunglasses with rounded frames."},  // Baguette
    {"FaceLune_Flowers", "Black hair pinned up in a round bun at the back, with loose strands falling to the neck and a big red rose on the right side."},  // Flowers
    {"FaceLune_Gestral", "A gestral's brush. A dented metal headband circles the head, and all the black hair stands straight up out of it, fanning wide like the bristles of a giant paintbrush."},  // Gestral
    {"FaceLune_Sirene", "All the black hair stands up on end, as tall again as the head, and its curling tips wave like seaweed under water. A plain purple band holds it at the hairline."},  // Sirène
    {"FaceLune_Esquie", "A golden crown of tall, stepped rays, like a sunburst, on long, glossy black waves that fall over the shoulders. The front is swept across the forehead."},  // Esquie
    {"FaceLune_Osquio", "A crown of jagged purple and blue crystal spikes on long, glossy waves, black, streaked and tipped with magenta. Smudged black makeup runs around the eyes."},  // Osquio
    // ---- Maelle: hair ----
    {"FaceMaelle_Default", "Bright red hair, pulled back into a long, thick ponytail tied high at the back. A loose parting falls to both sides of the face, and wispy strands escape around the ears."},  // Maelle
    {"FaceMaelle_Default_WhiteVersion", "Her usual long, high ponytail with loose strands around the face, in silvery white."},  // Ponytail White
    {"FaceMaelle_ActeIII", "Long, loose white hair, parted in the middle and full of soft waves, spilling over the shoulders and down the back."},  // Real Maelle
    {"FaceMaelle_Alicia", "Very long, pale silver hair worn loose. A heavy, wavy fringe falls right over one eye, and the rest hangs in waves over the shoulders."},  // Painted Me
    {"FaceAlicia_Default", "Long, loose white hair, parted in the middle and full of soft waves, spilling over the shoulders and down the back."},  // Alicia; the game shows Maelle's ponytail; written from the hair model
    {"FaceMaelle_Artist_s_One", "Long, loose red hair, almost straight, parted in the middle and swept back off the face, falling well down the back."},  // Artist
    {"FaceMaelle_Bald", "Shaved completely bald."},  // Bald
    {"FaceMaelle_Braid", "A thick, straight fringe down to the eyebrows, with a wavy lock left loose at each side of the face. The rest of the red hair is gathered low into one long, chunky braid down the back."},  // Braid
    {"FaceMaelle_Clea", "Very long, straight red hair with a soft fringe, held back by a wide black headband. It turns wavy down the back."},  // Clea
    {"FaceMaelle_DoubleBraid", "Parted in the middle, with a braid running back along each side of the head. The braids meet low at the back in a long, loose ponytail of red hair, and a few strands fall around the face."},  // Double Braid
    {"FaceMaelle_DoubleBun", "Two messy red buns, one high on each side of the head like little ears. Short, choppy strands hang loose around the face, and pins with a dangling green drop decorate the buns."},  // Double Bun
    {"FaceMaelle_DoubleBun_Long", "Two messy red buns, one high on each side of the head like little ears, with the rest of the hair falling long and wavy over the shoulders and down the back. A dangling pin decorates the buns."},  // Long Double Bun
    {"FaceMaelle_FrenchBob", "A smooth, rounded red bob that ends at the jaw, with a soft fringe over the forehead."},  // French Bob
    {"FaceMaelle_Short", "Short, straight red hair cut in a line at the jaw, parted at one side. One side is tucked behind the ear and the other hangs over the cheek."},  // Short
    {"FaceMaelle_Simon", "Extremely long, straight ash grey hair, down to the hips. Shorter layers frame the face, and stray strands float out behind."},  // Simon
    {"FaceMaelle_Voluminous", "A big, bouncy cloud of tight red curls down to the shoulders, parted at one side."},  // Voluminous
    {"FaceMaelle_DoubleBraid_WhiteVersion", "The Double Braid in silvery white: a braid along each side of the head, meeting low at the back in a long, loose ponytail."},  // Double Braid White
    {"FaceMaelle_Short_WhiteVersion", "The Short cut in silvery white: straight hair cut in a line at the jaw, parted at one side and tucked behind one ear."},  // Short White
    {"FaceMaelle_Rebellious", "Lune's cut in red: loose waves that brush the shoulders and flick out at the ends, parted in the middle, with a tiny braid running back on one side."},  // Rebellious
    {"FaceMaelle_Anniversary", "Red hair swept back and tied high at the back in one long, neat braid that hangs far down the back. Loose strands frame the face."},  // Anniversary
    {"FaceMaelle_MessyBun", "A wispy fringe, with long strands loose at the sides. The rest of the red hair is pulled back into a low, messy bun, with a loose tail spilling out of it and ribbons trailing."},  // Messy Bun
    {"FaceMaelle_Vintage", "Parted at one side and swept back from the face, the red hair falls past the shoulders in long, polished waves that end in thick curls, like an old film star's."},  // Vintage
    {"FaceMaelle_Chic", "A tall black top hat. Under it, the red hair is pinned into a small bun low on the neck, with little curls peeking out over the forehead and by the ears."},  // Chic
    {"FaceMaelle_Baguette", "A red beret, tilted to one side, with the red hair tied back low in a long ponytail and loose strands around the face."},  // Baguette
    {"FaceMaelle_Flowers", "Red hair pinned up in a round bun at the back. A garland of red and white roses runs over the top of the head, biggest on the right side, and gold hoop earrings hang below."},  // Flowers
    {"FaceMaelle_Gestral", "A gestral's brush. A dented metal headband circles the forehead over a loose fringe, and the rest of the red hair is pulled up through a metal ring on top of the head, bursting out in two wide fans like the bristles of a split paintbrush."},  // Gestral
    {"FaceMaelle_Gestral_WhiteVersion", "A gestral's brush. A dented metal headband circles the forehead over a loose fringe, and the rest of the silvery white hair is pulled up through a metal ring on top of the head, bursting out in two wide fans like the bristles of a split paintbrush."},  // Gestral White
    {"FaceMaelle_Esquie", "Red hair with a thick, straight fringe, and on each side at the back two round buns stacked one above the other. From each pair hangs a long tail, tied at intervals so it puffs out like a string of beads. Thin braids hang between them."},  // Esquie
    {"FaceMaelle_Osquio", "Half scarlet, half black hair, with a thick, straight fringe, and on each side at the back two round buns stacked one above the other. From each pair hangs a long tail, tied at intervals so it puffs out like a string of beads. Thin braids hang between them. Smudged black makeup runs around the eyes."},  // Osquio
    // ---- Monoco. His face is a long black board with a pointed end, painted with red symbols, fixed to a wooden head: hair ----
    {"FaceMonoco_Default", "A huge, thick grey mane, like a lion's, bristling all around his face: a long black wooden board, painted with red symbols."},  // Monoco
    {"FaceMonoco_Pure", "His usual huge mane, in black, around the long black board of his face with its red symbols."},  // Pure
    {"FaceMonoco_Bald", "No mane at all. It leaves a plain, cracked wooden head like an egg, with the long black board of his face fixed to the front."},  // Bald
    {"FaceMonoco_Viking", "A silver-grey Viking style. Rows of thin braids with metal clasps hang at the sides, and two thick braids come together under the chin like a beard, ending in a tuft."},  // Viking
    {"FaceMonoco_FrenchBob", "A neat, rounded grey bob with a fringe that flops over the top of his board of a face."},  // French Bob
    {"FaceMonoco_DoubleBun", "Two enormous, fluffy grey buns, each as big as his head, with long, wavy hair hanging down beside his face."},  // Double Bun
    {"FaceMonoco_Anniversary", "Two thick, icy silver braids, one on each side, so long that they hang far below the head, glinting with small crystals. A short fringe sits on top."},  // Anniversary
    {"FaceMonoco_Simon", "Extremely long, straight ash grey hair, streaming down behind the bare wooden head."},  // Simon
    {"FaceMonoco_Chic", "A black top hat, set at a tilt on flowing white hair that flicks out at the ends, and a little white moustache, stuck on his board of a face."},  // Chic
    {"FaceMonoco_Baguette", "A red beret, a fluffy ball of grey hair over each ear like an old lady's buns, and red sunglasses perched on his board of a face."},  // Baguette
    {"FaceMonoco_Flowers", "The Viking style, with thin braids at the sides and two thick ones under the chin, and a big red rose at the temple."},  // Flowers
    {"FaceMonoco_Esquie", "A great, long mass of silver curls and waves that surrounds his face and hangs down over the chest."},  // Esquie
    {"FaceMonoco_Osquio", "A great, long mass of purple and blue curls. His face becomes a white board with black symbols and a pale, scowling mask in the middle, crowned with dark spikes."},  // Osquio
    // ---- Sciel: hair ----
    {"FaceSciel_Default", "Auburn hair with a wispy fringe and long strands loose at the sides. The rest is pulled back into a low, messy bun, with a loose tail spilling out of it and ribbons trailing."},  // Sciel
    {"FaceSciel_Default_WhiteVersion", "Her usual low, messy bun with its wispy fringe and loose strands, in silvery white."},  // Messy Bun White
    {"FaceSciel_Artist_s_One", "Long, loose auburn hair, almost straight, parted in the middle and swept back off the face, falling well down the back."},  // Artist
    {"FaceSciel_Bald", "Shaved completely bald. The geometric tattoo climbing her neck stands out all the more."},  // Bald
    {"FaceSciel_Braid", "A thick, straight fringe down to the eyebrows, with a wavy lock left loose at each side of the face. The rest of the auburn hair is gathered low into one long, chunky braid down the back."},  // Braid
    {"FaceSciel_Clea", "Very long, straight auburn hair with a soft fringe, held back by a wide black headband. It turns wavy down the back."},  // Clea
    {"FaceSciel_DoubleBraid", "Parted in the middle, with a braid running back along each side of the head. The braids meet low at the back in a long, loose ponytail of auburn hair, and a few strands fall around the face."},  // Double Braid
    {"FaceSciel_DoubleBun", "Two messy auburn buns, one high on each side of the head like little ears. Short, choppy strands hang loose around the face, and pins with a dangling green drop decorate the buns."},  // Double Bun
    {"FaceSciel_DoubleBun_Long", "Two messy auburn buns, one high on each side of the head like little ears, with the rest of the hair falling long and wavy over the shoulders and down the back. A dangling pin decorates the buns."},  // Long Double Bun
    {"FaceSciel_FrenchBob", "A smooth, rounded auburn bob that ends at the jaw, with a straight fringe over the forehead."},  // French Bob
    {"FaceSciel_Short", "Short, straight auburn hair cut in a line at the jaw, parted at one side. One side is tucked behind the ear and the other hangs over the cheek."},  // Short
    {"FaceSciel_Simon", "Extremely long, straight ash grey hair, down to the hips. Shorter layers frame the face, and stray strands float out behind."},  // Simon
    {"FaceSciel_Voluminous", "A big, bouncy cloud of tight auburn curls down to the shoulders, parted at one side."},  // Voluminous
    {"FaceSciel_Rebellious", "Lune's cut in auburn: loose waves that brush the shoulders and flick out at the ends, parted in the middle, with a tiny braid running back on one side."},  // Rebellious
    {"FaceSciel_Anniversary", "Shaggy auburn hair past the shoulders, cut in long, feathery layers that flick outwards, with a wispy fringe down to the eyes."},  // Anniversary
    {"FaceSciel_CurlyShort", "A short, round mop of springy, dark auburn curls, with little ringlets dropping onto the forehead."},  // Short Curly
    {"FaceSciel_OldConcept", "A brown bob that slopes down longer towards the front, parted in the middle and tucked behind one ear. Some of the hair at the back is tied up in a high ponytail."},  // Plunging Bob; the ponytail is from the hair model
    {"FaceSciel_Ponytail", "Auburn hair swept back into a long, thick ponytail, tied high at the back, with loose strands falling around the face."},  // Ponytail
    {"FaceSciel_Vintage", "Parted at one side and swept back from the face, the auburn hair falls past the shoulders in long, polished waves that end in thick curls, like an old film star's."},  // Vintage
    {"FaceSciel_Baguette", "A red beret over her usual low, messy bun, with its wispy fringe, loose strands and trailing ribbons."},  // Baguette
    {"FaceSciel_Flowers", "Auburn hair pinned up in a round bun at the back, with a wispy fringe and loose curls down to the shoulders. A garland of red and white roses runs over the top of the head."},  // Flowers
    {"FaceSciel_Gestral", "A gestral's brush. A dented metal headband circles the head, and all the auburn hair rises out of it to a single point high above, like the tip of a wet paintbrush."},  // Gestral
    {"FaceSciel_Esquie", "A golden crown of tall, stepped rays, like a sunburst, on long, glossy auburn waves that fall over the shoulders. The front is swept across the forehead."},  // Esquie
    {"FaceSciel_Osquio", "A crown of jagged purple and blue crystal spikes on long, glossy waves, dark brown, turning to deep blue. Smudged black makeup runs around the eyes."},  // Osquio
    // ---- Verso: hair ----
    {"FaceVerso_Default", "Wavy black hair down to the bottom of the neck, parted at one side, with bold white streaks where it sweeps across the forehead. A dark moustache and beard, as with all his haircuts."},  // Verso
    {"FaceVerso_Default_WhiteVersion", "His usual swept, wavy hair, all in silvery white. The beard and eyebrows stay black."},  // Expedition White
    {"FaceVerso_Bald", "Shaved completely bald, keeping the beard. Scars show on the side of the scalp."},  // Bald
    {"FaceVerso_bun", "Black hair with pale streaks, combed to one side in a smooth wave over the forehead and gathered into a small, neat bun low at the back of the head."},  // Bun
    {"FaceVerso_BunBraid", "Black hair pulled up into a messy knot at the top of the back of the head. Loose strands hang over the forehead and temples, and a thin braid dangles at the nape."},  // Bun Braid
    {"FaceVerso_Samourai", "Half up, half down: the front is swept back, black with a white streak, into a small bun at the back of the head, and the rest hangs in waves down the neck."},  // Samurai
    {"FaceVerso_Handsome", "Gustave's cut: short, thick waves swept back off the forehead, black, with white streaks on one side."},  // Gustave's Haircut
    {"FaceVerso_Anniversary", "Long, wavy black hair down to the shoulders, parted at one side, with thin pale streaks and one side falling across the brow."},  // Anniversary
    {"FaceVerso_Curly", "A mop of tight black curls that tumbles over the forehead, short at the neck."},  // Curly
    {"FaceVerso_Renoir", "Thick black hair to the nape, parted at one side. A big, loose sweep streaked with white falls across the forehead, down to the eyes."},  // Renoir
    {"FaceVerso_Simon", "Extremely long ash grey hair, parted in the middle, with waves framing the face. It streams down the back to the hips."},  // Simon
    {"FaceVerso_Chic", "A tall black silk top hat over wavy black hair down to the bottom of the neck."},  // Chic
    {"FaceVerso_Baguette", "A red beret, tilted to one side over his usual black and white waves, and small round black sunglasses with gold frames."},  // Baguette
    {"FaceVerso_Flowers", "Short black waves with pale streaks, swept back off the forehead, with a red rose tucked behind the right ear."},  // Flowers
    {"FaceVerso_Gestral", "A gestral's brush, exploded. A dark metal headband circles the forehead, and above it stiff black hair bursts out in every direction, wider than the shoulders, like a worn-out paintbrush."},  // Gestral
    {"FaceVerso_Esquie", "A shaggy black mullet: a choppy, short fringe, cropped around the ears and long down the neck. A spiky cuff curls around one ear."},  // Esquie
    {"FaceVerso_Osquio", "A shaggy mullet, black with deep blue streaks, with a choppy, short fringe and long hair down the neck. A spiky cuff curls around one ear, and smudged black makeup runs around the eyes."},  // Osquio
};

}  // namespace

std::string_view wardrobe_look(std::string_view item) {
    for (const Look& l : kLooks)
        if (iequals(l.item, item)) return l.text;
    return {};
}

}  // namespace e33::core
