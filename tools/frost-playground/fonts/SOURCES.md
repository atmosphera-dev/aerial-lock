# Playground font candidates

The 16 bundled clock families use the SIL Open Font License 1.1.
Google Sans and Orbitron reuse [product font files](../../../Themes/ATTRIBUTION.md)
with their own source and checksum notices; Orbitron has a marked zero.
All other files are loaded only by the playground.

| Font | Upstream release or pinned directory | Default zero at 600 / 700 |
| --- | --- | --- |
| Inter Variable | [Inter v4.1](https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip), `InterVariable.ttf` and `LICENSE.txt` | Plain / plain. Optional `zero` feature gives a slash; the playground leaves it off. |
| IBM Plex Sans | [Google Fonts `ofl/ibmplexsans`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/ibmplexsans), `IBMPlexSans[wdth,wght].ttf` | Plain / plain |
| Manrope | [Google Fonts `ofl/manrope`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/manrope), `Manrope[wght].ttf` | Plain / plain |

The zero checks used `hb-view --variations=wght=600` and `wght=700` with
default features, then `--features=zero=1` for the Inter comparison. Plain
means the counter contains neither a dot nor a slash at either weight.

## SHA-256 of bundled files

Font bytes are unmodified. Licenses retain the upstream text with LF line
endings and no trailing spaces.

```text
4989b125924991b90d05b2d16e0e388c48f7d5bb8b30539bbf9c755278d0ccaf  inter/InterVariable.ttf
262481e844521b326f5ecd053e59b98c8b2da78c8ee1bdbb6e8174305e54935a  inter/OFL.txt
3b031aa4216174205bd8471f88a49b91f093169e9e87bd5262242bc5967fe2e3  ibmplexsans/IBMPlexSansVariable.ttf
d741e57d5f865e294df801f96b7b5161a88b211df65887e4358d271c9fc5fb4f  ibmplexsans/OFL.txt
3ae11c49db0455a3cc33e37d380f20fdb8c7f8b41dc07625c177e3d87a9d6ae6  manrope/ManropeVariable.ttf
d6a309fcfb963d329a93baf9df66fa5f3c23a4be2b5f67edf24d6cafecde12ac  manrope/OFL.txt
```

## Display candidates

All files below come from [google/fonts](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683)
at commit `4662aa00aa3cbe69de11428b65ead922c2ab9683`. Each source link
identifies the upstream directory and all local filenames match upstream.
Every directory has a SIL Open Font License 1.1 file.

For the display candidates with a recorded zero check, HarfBuzz shaped the default `0` at each upright weight (100-unit steps for
variable fonts; every upright face for static families). FontTools checked
that the shaped outline had a single unmarked counter and that `0123456789:`
was covered. The existing marked-zero Orbitron remains labeled in the picker.

The slider offers each supplied upright weight in the 100-900 range; it
never synthesizes missing weights.

| Family | Upstream source path | Available picker weights | Default zero |
| --- | --- | --- | --- |
| Albert Sans | [`ofl/albertsans`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/albertsans) | 100-900 | Plain |
| Barlow Condensed | [`ofl/barlowcondensed`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/barlowcondensed) | 100-900 | Plain |
| Bebas Neue | [`ofl/bebasneue`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/bebasneue) | 400 | Plain |
| Chakra Petch | [`ofl/chakrapetch`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/chakrapetch) | 200-700 | Plain |
| Exo 2 | [`ofl/exo2`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/exo2) | 100-900 | Plain |
| Noto Sans | [`ofl/notosans`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/notosans) | 100-900 | Not checked |
| Poppins | [`ofl/poppins`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/poppins) | 100-900 | Plain |
| Quicksand | [`ofl/quicksand`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/quicksand) | 300-700 | Plain |
| Raleway | [`ofl/raleway`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/raleway) | 100-900 | Plain |
| Rubik | [`ofl/rubik`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/rubik) | 300-900 | Plain |
| Urbanist | [`ofl/urbanist`](https://github.com/google/fonts/tree/4662aa00aa3cbe69de11428b65ead922c2ab9683/ofl/urbanist) | 100-900 | Plain |

## SHA-256 of display candidates

```text
7dc41c3007a04ff8521f61ee264d0639018824242273500493f724a3e8ee1c45  albertsans/OFL.txt
8fe5d4cf5822d7096d4d17ad781c90f97c745ac13a22be619db74966fba45fda  albertsans/AlbertSans[wght].ttf
10b0e6bb43166a50fbe7cde2895bd7f703738a5da843acb5c97c95dc9ea26817  barlowcondensed/OFL.txt
e74b750df582c608f35db467b711b2b60d2217618e85e60b72b42dfd00446cab  barlowcondensed/BarlowCondensed-Black.ttf
e476562ec9c1e16cf16475895b511f08c804f438cc9a9f80a44ea50a0eeb5b65  barlowcondensed/BarlowCondensed-Bold.ttf
724c9c25952d5f4a2d87185d9767aa006144c5f0d944dc05bf7d5d603551c260  barlowcondensed/BarlowCondensed-ExtraBold.ttf
19e3c4a81dc7fcee8c38ab6be3819fcc45d3f3822f011ac7b4bd550e6502b80f  barlowcondensed/BarlowCondensed-ExtraLight.ttf
2c37e1e6b5feb71d38a42e6180d2e2f4ca1aad22cfecbd017430f3863deba67d  barlowcondensed/BarlowCondensed-Light.ttf
262bd143292ce479ee0cd09a42b47ab173fca8e9c6eb5ed0b5c8a845bc371d17  barlowcondensed/BarlowCondensed-Medium.ttf
583cec5da3b84bc4dc7c9c72e2a565c94d34e431518b19d7e250b7830ad5f996  barlowcondensed/BarlowCondensed-Regular.ttf
7b619d14bc2327509a9ef32b0890f709626f7ecc9ff61191c2a4314c5499d2d9  barlowcondensed/BarlowCondensed-SemiBold.ttf
68afe339b8503a9d74b2c3b5b0c521ea5333461f29aeaf7c680141482114d85a  barlowcondensed/BarlowCondensed-Thin.ttf
1ad713665104ebc1ad80176b6b14f2d7dbc91aeed4180855a9514bb350b52e31  bebasneue/OFL.txt
08e4623805102d819f58601e46e345648846075e363b2ceb23313c2d1c83ec73  bebasneue/BebasNeue-Regular.ttf
4a1d840eb0b2df8553804d844960a15773ca5af5d5c9803745307db8c617540b  chakrapetch/OFL.txt
65fbf76d95651697275e19db4d717c0e95a789ddd3476478b05292104db278a0  chakrapetch/ChakraPetch-Bold.ttf
1bbaf8f6f9f32dcabb723071ae7fca72f5c66a106f2613f2bd9210722debec36  chakrapetch/ChakraPetch-ExtraLight.ttf
13a106a367b903fb509ed11e7c921589a0d42c22540510d3ca8f6c7343bef76b  chakrapetch/ChakraPetch-Light.ttf
d480f4f97405fac3600652e2e14fd0b14339031c0af4da11582994878f04d919  chakrapetch/ChakraPetch-Medium.ttf
98fcd638baa5c81ff0316b7538ce330ee3b23b1302726de3526d5933a8ecf986  chakrapetch/ChakraPetch-Regular.ttf
45264de3204ddbd5fb3e14a2402acd5c630d16650ae5fc221d2c52da46a6734b  chakrapetch/ChakraPetch-SemiBold.ttf
41970aabe4fafb48410304c00fa10f29c03318f142b9928f332ecb15bb404b78  exo2/OFL.txt
205a448676a2586f9c57c25f3d5c58ca8db7e6cf5edf7506783a010c6fe2bfb5  exo2/Exo2[wght].ttf
bfb7bb691513f12e734dc346c03a03f784912432d7e3fa8e56efcf906fe86b3d  notosans/NotoSans[wdth,wght].ttf
e2e177a32561584d4fc13aaa3cd8e53758a12910f013fe9ca125419111722029  notosans/OFL.txt
8503c30a4d7e09c4c09015fee42f829f18acbe6330755e9930ba50ea44eaa157  poppins/OFL.txt
d82aaaf98a9283f9a8edd24e51173337d8eaf09e25cd3d98831f8ec8461748a1  poppins/Poppins-Black.ttf
983676516167748b74de6f4771fb384c664fd913acb8b471122ecacf5da5ea6c  poppins/Poppins-Bold.ttf
f2ab17c1a63a0ecc12c2461848fc8a469395e3cd2d641803e889c643d9f958e1  poppins/Poppins-ExtraBold.ttf
55c03314cc754e26f741f97890e5e9cbe3b3278fe3abcecfecafd60111b2643d  poppins/Poppins-ExtraLight.ttf
650ba57fa99d12ec40c31ccfb680be656be4497fbe14164617d67e32ffe9cd46  poppins/Poppins-Light.ttf
90373e7d838d32468438fc3e152dca0bdb12edcab99ea639f158790b1ba1fd05  poppins/Poppins-Medium.ttf
7e65201e9b79159e2300267cc885e16c8dcef2424cdfa09a29bfb0980a94a7ba  poppins/Poppins-Regular.ttf
d3bf1bdaf0550e83da9ac0b1d1d9fe6db086835a83aa28578e609a394b9a0286  poppins/Poppins-SemiBold.ttf
6d8e5d9d29140cc93e321745fa1243c67889e6bc3639ec34db64f3da7a496352  poppins/Poppins-Thin.ttf
b4578833b5c1ce3a9a811df806760ba4e98566c3b52689808fa1290f946450fc  quicksand/OFL.txt
39c9b64223561f56aaff6062a6f04063c4fc86809ad6768722c06614d977e1cc  quicksand/Quicksand[wght].ttf
c62d0f4b78825cbf2d99ac7ea3dd163f645210efa032243731184c9f86a6eab6  raleway/OFL.txt
8bbcc3eb8275c388f4bcd998832f8a4b943eadbaf6a595205312774b5951aefb  raleway/Raleway[wght].ttf
3cb6a6084f5d942a8f3b5fda0f6a90dde18d7f7f1798886f4043d18f8c1a811e  rubik/OFL.txt
1b3a7437ba2af80e465e773ed60c5036d1ba6ace492d89046dbcf18fb31e4e88  rubik/Rubik[wght].ttf
701954706522139355e4ce4032e771ed1c265fa2c7f41f53f24dcaefd6402562  urbanist/OFL.txt
748362d51eb276840e9f0023cd2d98299bf709a95fb3a5ae4ffcb624c638ebb9  urbanist/Urbanist[wght].ttf
```
