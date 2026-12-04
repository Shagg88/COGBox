# Renderer map across the four games

Our own index of the engine renderer functions in the four executables, from decompiling them (Ghidra, in the
cloud; no game code kept here). Each Judgment function that uses at least two renderer names (shader parameters,
render targets, settings) is matched to the function in the other games that uses the most similar set
(Jaccard >= 0.5). Use it to carry a renderer fix from one game to the others. Addresses are guest addresses in
the title-updated images; "-" = no match found (the function differs or is inlined there).

817 Judgment functions; matched in Gears 3: 755, Gears 2: 349, Gears 1: 122.

## materials / shaders (317)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x82306AF8 | 0x82310B30 | 0x8228E9B8 | 0x82344E30 |
| 0x8230A038 | 0x82313C60 | 0x82291648 | 0x82377B10 |
| 0x823C1A08 | 0x823C63B8 | 0x82312F38 | 0x824CD2D8 |
| 0x823C23D8 | 0x823C6F28 | 0x82317110 | 0x824D0508 |
| 0x823C2648 | 0x823C7198 | 0x82317110 | 0x824D0508 |
| 0x823C2D78 | 0x823C78C8 | 0x82313CF0 | 0x824CDA10 |
| 0x823C4F10 | 0x823C63B8 | 0x82312F38 | 0x824CD2D8 |
| 0x823C6258 | 0x823CAC38 | 0x82317110 | 0x824D0508 |
| 0x823C6498 | 0x823CAE78 | 0x82317110 | 0x824D0508 |
| 0x8240C9E0 | 0x8240A050 | 0x8234BEC8 | 0x8254F100 |
| 0x82658888 | 0x82643BC0 | 0x825493A0 | 0x82524DB0 |
| 0x827D8748 | 0x827CF5D8 | 0x8273EF58 | 0x8299A598 |
| 0x827D8910 | 0x827CF5D8 | 0x8273EF58 | 0x8299A598 |
| 0x828B5828 | 0x8289EFA8 | 0x825C4330 | 0x824D2B30 |
| 0x828BD910 | 0x828A7098 | 0x825C4330 | 0x824D2B30 |
| 0x82B25C80 | 0x82A8B6A0 | 0x82921C58 | 0x8221FD48 |
| 0x83034F50 | 0x82F7E540 | 0x82F28348 | 0x82EA2090 |
| 0x83034FF8 | 0x82F7E5E8 | 0x82F283F0 | 0x82EA2128 |
| 0x830350A0 | 0x82F7E690 | 0x82F28498 | 0x82EA21C0 |
| 0x830372B8 | 0x82F80758 | 0x82F29FA8 | 0x82E9F4E8 |
| 0x8303AFE8 | 0x82F83FF0 | 0x82F2BB20 | 0x82EA3428 |
| 0x8303B090 | 0x82F84098 | 0x82F2BBC8 | 0x82EA34C0 |
| 0x830646E0 | 0x82FAADB0 | 0x82F4D8C8 | 0x82E9FDD0 |
| 0x83064980 | 0x82FAB050 | 0x82F4DAC0 | 0x82E9FE68 |
| 0x83064AD0 | 0x82FAB1A0 | 0x82F4DB68 | 0x82E9FF00 |

(292 more in the cloud index.)

## shadows (181)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x82359250 | 0x82361DE0 | 0x822C7368 | 0x82532E10 |
| 0x823594F0 | 0x82361DE0 | 0x822C7368 | 0x82532E10 |
| 0x82359790 | 0x82361DE0 | 0x822C7368 | 0x82532E10 |
| 0x82359A30 | 0x82361DE0 | 0x822C7368 | 0x82532E10 |
| 0x82359CD0 | 0x82361DE0 | 0x822C7368 | 0x82532E10 |
| 0x82359F70 | 0x82361DE0 | 0x822C7368 | 0x82532E10 |
| 0x8235A210 | 0x82361DE0 | 0x822C7368 | 0x82532E10 |
| 0x8235A4B0 | 0x82361DE0 | 0x822C7368 | 0x82532E10 |
| 0x8235A750 | 0x82361DE0 | 0x822C7368 | 0x82532E10 |
| 0x82380F80 | 0x82387838 | 0x822F5A30 | 0x825312F0 |
| 0x82381150 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x82381260 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x82381498 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x823815C8 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x823816E8 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x82383330 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x823834A0 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x82383610 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x82383780 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x823838F0 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x82383A60 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x82383BD0 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x82383D40 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x82383EB0 | 0x82387A08 | 0x822F5C38 | 0x82532BD0 |
| 0x823F6308 | 0x82387838 | 0x822F5A30 | 0x825312F0 |

(156 more in the cloud index.)

## post-process chain / uber post (105)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x8278D320 | 0x82775C20 | 0x82686538 | 0x822D8660 |
| 0x83069FC8 | 0x82FAFA20 | 0x82F505F8 | 0x82EA3130 |
| 0x8306A118 | 0x82FAFAC8 | 0x82F506A0 | 0x82EA31C8 |
| 0x83042EA8 | 0x82F8AD58 | 0x82F2D6C0 | - |
| 0x83064788 | 0x82FAAE58 | 0x82F4D970 | - |
| 0x83064830 | 0x82FAAF00 | 0x82F4DA18 | - |
| 0x829A2300 | 0x8297DE98 | - | - |
| 0x8303D028 | 0x82F85E98 | - | - |
| 0x8303D0D0 | 0x82F85F40 | - | - |
| 0x8303D178 | 0x82F85FE8 | - | - |
| 0x8303D220 | 0x82F86090 | - | - |
| 0x8303D2C8 | 0x82F86138 | - | - |
| 0x8303D370 | 0x82F861E0 | - | - |
| 0x8303D418 | 0x82F86288 | - | - |
| 0x8303D4C0 | 0x82F86330 | - | - |
| 0x8303D568 | 0x82F863D8 | - | - |
| 0x8303D610 | 0x82F86480 | - | - |
| 0x8303D6B8 | 0x82F86528 | - | - |
| 0x8303D760 | 0x82F865D0 | - | - |
| 0x8303D808 | 0x82F86678 | - | - |
| 0x8303D8B0 | 0x82F86720 | - | - |
| 0x8303D958 | 0x82F867C8 | - | - |
| 0x8303DA00 | 0x82F86870 | - | - |
| 0x8303DAA8 | 0x82F86918 | - | - |
| 0x8303DB50 | 0x82F869C0 | - | - |

(80 more in the cloud index.)

## scene targets / render-target setup (61)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x82368118 | 0x8236FB90 | 0x822D6878 | 0x829B88C8 |
| 0x823B3FB0 | 0x823B8780 | 0x82370EB0 | 0x8255A548 |
| 0x827BEF08 | 0x827A6E28 | 0x82706F08 | 0x829C37E8 |
| 0x827DECB8 | 0x827C5908 | 0x82732150 | 0x829BBC58 |
| 0x827F6598 | 0x827DBAF8 | 0x82739EE8 | 0x82996120 |
| 0x823B4240 | 0x823B8A10 | 0x82370BE8 | - |
| 0x82994BF0 | 0x82974190 | 0x82818B58 | - |
| 0x82369C18 | 0x82371660 | - | - |
| 0x823844D8 | 0x8238A950 | - | - |
| 0x8242BB28 | 0x824256A8 | - | - |
| 0x827C33E8 | 0x827AB308 | - | - |
| 0x82929C58 | 0x8290B888 | - | - |
| 0x83040F28 | 0x82F88DD8 | - | - |
| 0x83040FD0 | 0x82F88E80 | - | - |
| 0x83041078 | 0x82F88F28 | - | - |
| 0x83041120 | 0x82F88FD0 | - | - |
| 0x830411C8 | 0x82F89078 | - | - |
| 0x83041270 | 0x82F89120 | - | - |
| 0x83041318 | 0x82F891C8 | - | - |
| 0x830413C0 | 0x82F89270 | - | - |
| 0x83041468 | 0x82F89318 | - | - |
| 0x83041510 | 0x82F893C0 | - | - |
| 0x830415B8 | 0x82F89468 | - | - |
| 0x83041660 | 0x82F89510 | - | - |
| 0x83041708 | 0x82F895B8 | - | - |

(36 more in the cloud index.)

## fog (42)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x8279F788 | 0x82787E60 | 0x827195A0 | 0x829BA450 |
| 0x8246A3D8 | 0x82464570 | 0x8238A7B8 | - |
| 0x82793300 | 0x8277BC30 | 0x82705AE0 | - |
| 0x8279E288 | 0x82786A60 | 0x82719368 | - |
| 0x8279FBD8 | 0x827881A8 | 0x827197D0 | - |
| 0x83060DC8 | 0x82FA7498 | 0x82F4B6A8 | - |
| 0x83060E70 | 0x82FA7540 | 0x82F4B750 | - |
| 0x83065138 | 0x82FAB808 | 0x82F4DF58 | - |
| 0x830651E0 | 0x82FAB8B0 | 0x82F4E000 | - |
| 0x83065678 | 0x82FABB50 | 0x82F4E150 | - |
| 0x830661A0 | 0x82FAC288 | 0x82F4E3B8 | - |
| 0x83066248 | 0x82FAC330 | 0x82F4E460 | - |
| 0x830662F0 | 0x82FAC3D8 | 0x82F4E508 | - |
| 0x83066398 | 0x82FAC480 | 0x82F4E5B0 | - |
| 0x83066440 | 0x82FAC528 | 0x82F4E658 | - |
| 0x830664E8 | 0x82FAC5D0 | 0x82F4E700 | - |
| 0x83066590 | 0x82FAC678 | 0x82F4E7A8 | - |
| 0x83066638 | 0x82FAC720 | 0x82F4E850 | - |
| 0x830666E0 | 0x82FAC7C8 | 0x82F4E8F8 | - |
| 0x83066788 | 0x82FAC870 | 0x82F4E9A0 | - |
| 0x823B72A0 | 0x823BB938 | - | - |
| 0x82792538 | 0x8277AF10 | - | - |
| 0x82792658 | 0x8277B030 | - | - |
| 0x8279F9F0 | 0x82787FE8 | - | - |
| 0x83065288 | 0x82FAB958 | - | - |

(17 more in the cloud index.)

## other (25)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x823A0538 | 0x823A4F48 | 0x82308420 | - |
| 0x823A07C8 | 0x823A4F48 | 0x82308420 | - |
| 0x824284C8 | 0x82422188 | 0x823625A0 | - |
| 0x8242DA10 | 0x82422188 | 0x823625A0 | - |
| 0x8242DD40 | 0x82422188 | 0x823625A0 | - |
| 0x8255C840 | 0x8254CCE0 | 0x8249FAA8 | - |
| 0x8239E198 | 0x823A2CB0 | - | - |
| 0x823B5D58 | 0x823BA530 | - | - |
| 0x8240EFD8 | 0x8240C650 | - | - |
| 0x82429220 | 0x82422ED0 | - | - |
| 0x82512A70 | 0x825047C8 | - | - |
| 0x8263B770 | 0x826285D8 | - | - |
| 0x82749FB0 | 0x827324C0 | - | - |
| 0x82787EE0 | 0x82770700 | - | - |
| 0x827F3100 | 0x827D8CB0 | - | - |
| 0x827FF120 | 0x827E4510 | - | - |
| 0x827FF480 | 0x827E4510 | - | - |
| 0x827FF8A0 | 0x827E4510 | - | - |
| 0x8284E528 | 0x82833A80 | - | - |
| 0x82D4CCC0 | 0x82C6EF00 | - | - |
| 0x82D4D750 | 0x82C6F990 | - | - |
| 0x82D53168 | 0x82C75430 | - | - |
| 0x82D53608 | 0x82C75430 | - | - |
| 0x82D53E18 | 0x82C75430 | - | - |
| 0x827073C0 | - | - | - |

## ambient occlusion (18)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x82789610 | 0x82771E30 | 0x826FBF30 | - |
| 0x830601F8 | 0x82FA68C8 | 0x82F49FE0 | - |
| 0x830602A0 | 0x82FA6970 | 0x82F4A088 | - |
| 0x830603B8 | 0x82FA6A88 | 0x82F4A250 | - |
| 0x83060460 | 0x82FA6B30 | 0x82F4A250 | - |
| 0x83060508 | 0x82FA6BD8 | 0x82F4A250 | - |
| 0x830605B0 | 0x82FA6C80 | 0x82F4A250 | - |
| 0x83060658 | 0x82FA6D28 | 0x82F4A250 | - |
| 0x83060700 | 0x82FA6DD0 | 0x82F4A250 | - |
| 0x830607A8 | 0x82FA6E78 | 0x82F4A250 | - |
| 0x83060850 | 0x82FA6F20 | 0x82F4A250 | - |
| 0x830608F8 | 0x82FA6FC8 | 0x82F4A3A0 | - |
| 0x830609A0 | 0x82FA7070 | 0x82F4A4B8 | - |
| 0x83060A48 | 0x82FA7118 | 0x82F4A560 | - |
| 0x83060AF0 | 0x82FA71C0 | 0x82F4AF38 | - |
| 0x83060B98 | 0x82FA7268 | 0x82F4AFE0 | - |
| 0x83060C78 | 0x82FA7348 | 0x82F4B558 | - |
| 0x83060D20 | 0x82FA73F0 | 0x82F4B600 | - |

## motion blur / velocity / temporal AA (16)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x8242C360 | 0x82425E90 | 0x823C7FC8 | 0x824593D8 |
| 0x827D8150 | 0x827C0480 | 0x8273EF58 | 0x8299A598 |
| 0x8306B728 | 0x82FB10D8 | 0x82F514E0 | 0x82EA24F0 |
| 0x8306B7D0 | 0x82FB1180 | 0x82F51588 | 0x82EA2588 |
| 0x8243BF10 | 0x8243BF40 | 0x82371060 | - |
| 0x82755BD0 | 0x8273C8F8 | - | - |
| 0x827A1758 | 0x82789C88 | - | - |
| 0x827A19C0 | 0x82789C88 | - | - |
| 0x83036AD8 | 0x82F800C8 | - | - |
| 0x8303ACF8 | 0x82F83D00 | - | - |
| 0x8303C8E0 | 0x82F858A0 | - | - |
| 0x8303C988 | 0x82F85948 | - | - |
| 0x8303CA30 | 0x82F859F0 | - | - |
| 0x8303CAD8 | 0x82F85A98 | - | - |
| 0x8303CB80 | 0x82F85B40 | - | - |
| 0x8303CC28 | 0x82F85BE8 | - | - |

## decals (15)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x823A01E0 | 0x823A4BF0 | 0x82308208 | - |
| 0x823B2FD8 | 0x823B7868 | 0x8230AE18 | - |
| 0x828B0848 | 0x82899ED8 | 0x8230AE18 | - |
| 0x828B3500 | 0x823B7868 | 0x8230AE18 | - |
| 0x83037C50 | 0x82F810F0 | 0x82F2A280 | - |
| 0x83037CC8 | 0x82F81168 | 0x82F2A2F0 | - |
| 0x83038CC0 | 0x82F82160 | 0x82F2A4F8 | - |
| 0x8306CA90 | 0x82FB25A0 | 0x82F2D220 | - |
| 0x8306CB80 | 0x82FB2690 | 0x82F2D300 | - |
| 0x8306CC70 | 0x82FB2780 | 0x82F2D3E0 | - |
| 0x825116D0 | 0x825037F8 | - | - |
| 0x828B0C38 | 0x8289A2C8 | - | - |
| 0x82A65FB0 | 0x82A19E80 | - | - |
| 0x8306C9A0 | 0x82FB24B0 | - | - |
| 0x82A60AA8 | - | - | - |

## depth of field / bloom / glare (14)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x83036C28 | 0x82F80218 | 0x82F29D60 | 0x82E9E930 |
| 0x83036CD0 | 0x82F802C0 | 0x82F29E08 | 0x82E9E9C8 |
| 0x83036B80 | 0x82F80170 | 0x82F29AC0 | - |
| 0x8243C220 | 0x8243C300 | - | - |
| 0x8243C598 | 0x8243C670 | - | - |
| 0x8243C880 | 0x8243C8B8 | - | - |
| 0x8243CBA8 | 0x8243CBE0 | - | - |
| 0x827C2540 | 0x827AA578 | - | - |
| 0x830368E0 | 0x82F7FED0 | - | - |
| 0x83036988 | 0x82F7FF78 | - | - |
| 0x83036A30 | 0x82F80020 | - | - |
| 0x8236BEB0 | - | - | - |
| 0x83036DB0 | - | - | - |
| 0x83036E58 | - | - | - |

## lighting (8)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x83066A70 | 0x82FACC00 | 0x82F4EA48 | 0x82EA35D8 |
| 0x83066B18 | 0x82FACCA8 | 0x82F4EAF0 | 0x82EA3670 |
| 0x8241F420 | 0x82412098 | 0x822F5B48 | - |
| 0x8241F5F8 | 0x82412098 | 0x822F5B48 | - |
| 0x823BC920 | 0x823C0D08 | - | - |
| 0x823BCAB0 | 0x823C0D08 | - | - |
| 0x826E6520 | 0x826D1B60 | - | - |
| 0x826F3A70 | 0x826D1B60 | - | - |

## light shafts (7)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x830676B0 | 0x82FAD840 | - | - |
| 0x83067758 | 0x82FAD8E8 | - | - |
| 0x83067800 | 0x82FAD990 | - | - |
| 0x830678A8 | 0x82FADA38 | - | - |
| 0x83067950 | 0x82FADAE0 | - | - |
| 0x830679F8 | 0x82FADB88 | - | - |
| 0x83067AA0 | 0x82FADC30 | - | - |

## distortion (4)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x830365D0 | 0x82F7FBC0 | 0x82F29858 | 0x82EA2E70 |
| 0x83036678 | 0x82F7FC68 | 0x82F29900 | 0x82EA2F08 |
| 0x83036720 | 0x82F7FD10 | 0x82F29708 | 0x82EA2D40 |
| 0x830367C8 | 0x82F7FDB8 | 0x82F297B0 | 0x82EA2DD8 |

## translucency (3)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x82369940 | 0x823713B8 | - | - |
| 0x82755730 | 0x8273C458 | - | - |
| 0x83064FD8 | 0x82FAB6A8 | - | - |

## canvas / UI (1)

| Judgment | Gears 3 | Gears 2 | Gears 1 |
|---|---|---|---|
| 0x82639B48 | 0x826268C8 | 0x8252C640 | 0x8238DEF8 |

## Our hooks inside renderer functions

- **Judgment TU4** (17): GowjCanvasMaterialTileFit, GowjCanvasTileClip, GowjFileHashOk, GowjGpuWaitStep, GowjNoFilmGrain, GowjPackageHashOk, GowjQuadClampToView, GowjQueryPollYield, GowjShaderCreatedPixel, GowjShaderCreatedVertex, GowjShadowCap, GowjUltrawideFov, GowjUltrawideNoVignette, GowjUltrawideSceneHeight, GowjUltrawideSharedMemory, GowjUltrawideTargetHeight, GowjWatchXGOffsetBaseTextureAddress
- **Gears 3 TU6** (20): Gow3CanvasMaterialTileFit, Gow3GpuWaitStep, Gow3ModFName, Gow3NoDynamicShadows, Gow3NoLightEnvShadows, Gow3PatchAniso16, Gow3QueryPollYield, Gow3ShaderCreatedPixel, Gow3ShaderCreatedVertex, Gow3ShadowCacheSkip, Gow3ShadowCap, Gow3TexturePoolSize, Gow3Tu6BlockHashOk, Gow3Tu6PackageHashOk, Gow3UltrawideNoConstrain, Gow3UltrawideSceneHeight, Gow3UltrawideSharedMemory, Gow3UltrawideSizeCheck, Gow3VoiceCallbackGone, Gow3WatchXGOffsetBaseTextureAddress
- **Gears 2 TU6** (34): Gow2AudioMixerWaitResult, Gow2CanvasMaterialTileFit, Gow2GpuWaitStep, Gow2HordeGuard, Gow2NoteTextureDefrag, Gow2PatchAniso16, Gow2PatchCoalescedResult, Gow2PatchCoalescedSkip, Gow2PatchTexturePoolSize, Gow2QueryKeepLate, Gow2QueryPollYield, Gow2QueryWaitStep, Gow2RtPoolBase, Gow2ShaderCreatedPixel, Gow2ShaderCreatedVertex, Gow2ShadowCap, Gow2ShadowValueCapA, Gow2ShadowValueCapB, Gow2UltrawideNoConstrain, Gow2UltrawideSceneHeight, Gow2UltrawideUiHeight, Gow2WatchDeferredFree, Gow2WatchInlineUnlockA, Gow2WatchInlineUnlockB, Gow2WatchLockCore, Gow2WatchMipRealloc, Gow2WatchPoolDefrag, Gow2WatchUnlock, Gow2WatchXGOffsetBaseTextureAddress, Gow2WatchXGOffsetResourceAddress, Gow2WatchXGSetCubeTextureHeaderEx, Gow2WatchXGSetIndexBufferHeader, Gow2WatchXGSetTextureHeaderEx, Gow2WatchXGSetVertexBufferHeader
- **Gears 1 TU5** (20): Gow1BootLockWait, Gow1CanvasMaterialTileFit, Gow1CheckpointFileName, Gow1CoalescedResult, Gow1CoalescedSkip, Gow1FilmsWidescreen, Gow1GpuWaitStep, Gow1LaunchChapterIndexHook, Gow1LaunchChapterTick, Gow1NativeDeviceHeight, Gow1NoGaussianBlurA, Gow1NoGaussianBlurB, Gow1PresentInterval, Gow1QueryWaitStep, Gow1ShaderCreatedPixel, Gow1ShaderCreatedVertex, Gow1SkipLogoStep2, Gow1SkipLogoTick, Gow1ViewFovB, Gow1WatchXGOffsetBaseTextureAddress
