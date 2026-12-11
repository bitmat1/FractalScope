/* SPDX-License-Identifier: MPL-2.0 */
/* The named factory presets of slots 1-3 (Appendix R): slot 1 traditional instruments, slot 2 classic synthesizer
 * sounds, slot 3 strange ones with many modulators. Each is a recipe, its name, then '|', then what it changes from
 * INIT, as KEY=VALUE tokens apart by spaces. Included by app.c (the unity build), after presets.c.
 *
 * Keys (a value: a whole number, or a name from the value's own list, '_' for a space: SAW, LOW24, 1/16, 1_BAR):
 *   OCT LEV PAN GLIDE                     HOME's values
 *   A D S R, A2 D2 S2 R2, A3 D3 S3 R3     ENV1 (the amplitude), ENV2, ENV3
 *   CUT RES DRV FT                        the filter (FT: LOW HIGH BAND NOTCH PEAK LOW24)
 *   DLY=mix DT DF DSYNC DDIV              the delay (DLY turns it on)
 *   CHO=mix CT CR CD                      the chorus (CHO turns it on)
 *   RV                                    the reverb's SEND
 *   XT XA XO XM, KA KK KR KM              DIST (TYPE AMOUNT TONE MIX), COMP (AMOUNT ATTACK RELEASE MIX)
 *   ARP AR AG AS AM LATCH KLOCK           the ARP: on, RATE, GATE, STEPS, MODE, LATCH, KEY LOCK
 *   SEQ SS SR SN SD                       the SEQ: on, STEPS, RATE, RANGE, DENSITY
 *   LnR LnS LnQ LnT LnP                   LFO n (1-3): RATE, SYNC, its division, RETRIG, PHASE
 *   OnL OnP OnT OnM                       oscillator n (1-4): LEVEL, PITCH (semitones), DETUNE (cents), MODE
 *   <window><field>                       a window (O1..O4, L1..L3, AW the ARP's, SW the SEQ's), its field: F the
 *                                         FUNCTION (set first: it starts from the function's own window), Z ZOOM,
 *                                         X (thousandths of the period), Y (hundredths), D DETAIL, W MORPH, V MORPH2,
 *                                         E EDGE
 *   M=SRC>DST:depth                       a matrix row (SRC: ENV1 .. ENV3, LFO1 .. LFO3, VEL, KEY, PRESS, RAND,
 *                                         WHEEL, ARP, SEQ1, SEQ2; DST: a key above, or PITCH, AMP, WARP)
 *   VEL                                   row 1's depth (VEL -> AMP, 50 % unless given; 0: no row)
 */

static const char *const FAC_SOUND[3][NPRESETS] = {
    {   /* slot 1: traditional instruments */
        "GRAND PIANO|O1F=SINE O2F=SINE O2M=PM O2L=50 O2T=3 O3F=TRI O3P=12 O3T=-4 O3L=25 A=0 D=118 S=0 R=74 A2=0"
        " D2=88 S2=0 R2=60 CUT=104 RES=5 DRV=0 M=ENV2>O2L:50 M=VEL>O2L:25 M=VEL>CUT:15 RV=22",
        "ELECTRIC PIANO|O1F=SINE O2F=SINE O2M=PM O2L=25 O3F=SINE O3L=30 O4F=SINE O4M=PM O4P=24 O4L=20 A=0 D=110 S=20"
        " R=78 A2=0 D2=80 S2=0 A3=0 D3=70 S3=0 M=ENV2>O2L:35 M=ENV3>O4L:50 M=VEL>O2L:30 L1F=SINE L1R=145"
        " M=LFO1>PAN:45 CHO=25 CR=40 RV=15 LEV=100 KA=40",
        "CHURCH ORGAN|O1F=WEIER O1W=300 O1V=0 O1D=50 O2F=WEIER O2W=250 O2V=200 O2D=40 O2P=-12 O2L=45 A=45 D=80 S=100"
        " R=92 CUT=110 RES=0 VEL=0 RV=65",
        "JAZZ ORGAN|O1F=SINE O2F=SINE O2P=12 O2L=70 O3F=SINE O3P=19 O3L=45 O4F=SINE O4P=24 O4L=35 A=0 D=60 S=100"
        " R=35 A2=0 D2=62 S2=0 M=ENV2>O3L:45 L1F=SINE L1R=151 M=LFO1>AMP:8 L2F=SINE L2R=150 M=LFO2>PAN:50 DRV=35"
        " CHO=30 CR=75 VEL=0 RV=15",
        "NYLON GUITAR|O1F=STRING O1X=180 O1W=560 O1V=550 O1D=35 A=0 D=110 S=100 R=72 CUT=96 RES=5 DRV=0 RV=20"
        " LEV=100 KA=60",
        "ACOUSTIC GUITAR|O1F=STRING O1X=110 O1W=640 O1V=250 O1D=75 A=0 S=100 R=75 CUT=108 RES=5 DRV=0 CHO=15 RV=18"
        " LEV=100 KA=65",
        "CONCERT HARP|O1F=STRING O1X=250 O1W=640 O1V=450 O1D=15 A=0 S=100 R=90 CUT=100 RES=5 DRV=0 RV=45 LEV=100"
        " KA=50",
        "FLUTE|O1F=SINE O2F=NOISE O2W=1000 O2L=6 O3F=TRI O3P=12 O3L=12 A=72 D=90 S=90 R=74 A2=0 D2=70 S2=0"
        " M=ENV2>O2L:15 L1F=SINE L1R=148 M=LFO1>PITCH:1 M=LFO1>AMP:8 CUT=98 RES=0 DRV=0 RV=28",
        "CLARINET|O1F=SQUARE FT=LOW24 CUT=76 RES=12 A=62 D=90 S=92 R=66 A2=40 D2=85 S2=40 M=ENV2>CUT:12 L1F=SINE"
        " L1R=140 M=LFO1>CUT:3 DRV=15 RV=20 LEV=70",
        "OBOE|O1F=SQUARE O1W=750 FT=BAND CUT=86 RES=30 A=58 D=90 S=90 R=62 L1F=SINE L1R=150 M=LFO1>PITCH:1 DRV=30"
        " RV=20 LEV=100",
        "TRUMPET|O1F=SAW O2F=SAW O2T=7 O2L=50 CUT=66 RES=18 A=48 D=85 S=85 R=60 A2=45 D2=82 S2=45 M=ENV2>CUT:30"
        " M=VEL>CUT:12 L1F=SINE L1R=150 M=LFO1>PITCH:1 RV=18",
        "FRENCH HORN|O1F=SAW O2F=TRI O2P=-12 O2L=45 FT=LOW24 CUT=58 RES=8 A=78 D=90 S=90 R=86 A2=75 D2=95 S2=50"
        " M=ENV2>CUT:18 RV=40",
        "BRASS SECTION|O1F=SAW O2F=SAW O2T=10 O2L=80 O3F=SAW O3T=-11 O3L=70 CUT=64 RES=10 A=52 D=90 S=88 R=70 A2=52"
        " D2=92 S2=40 M=ENV2>CUT:34 M=VEL>CUT:10 RV=22",
        "STRING ENSEMBLE|O1F=SAW O2F=SAW O2T=14 O2L=85 O3F=SAW O3P=-12 O3T=-9 O3L=45 CUT=86 RES=0 DRV=0 A=96 D=100"
        " S=95 R=102 CHO=45 CD=65 CR=35 RV=42",
        "SOLO CELLO|OCT=-1 O1F=SAW O2F=SQUARE O2W=200 O2L=30 FT=LOW24 CUT=76 RES=15 A=78 D=95 S=92 R=82 L1F=SINE"
        " L1R=147 M=LFO1>PITCH:1 M=VEL>CUT:18 RV=30",
        "PIZZICATO|O1F=STRING O1X=220 O1W=330 O1V=650 O1D=25 A=0 S=100 R=48 CUT=92 DRV=0 RV=35 LEV=100 KA=60",
        "CHOIR AAHS|O1F=SAW O2F=SAW O2T=9 O2L=80 O3F=SINE O3P=12 O3L=20 FT=BAND CUT=74 RES=28 A=96 D=100 S=95 R=100"
        " L1F=SINE L1R=145 M=LFO1>PITCH:1 L2F=SINE L2R=90 M=LFO2>CUT:4 CHO=50 CD=55 RV=55 LEV=100 KA=40",
        "MUSIC BOX|OCT=1 O1F=SINE O2F=SINE O2M=PM O2P=24 O2T=7 O2L=30 A=0 D=96 S=0 R=92 CUT=110 DRV=0 RV=40 LEV=100",
        "VIBRAPHONE|O1F=SINE O3F=SINE O3P=24 O3L=22 A=0 D=114 S=0 R=96 A3=0 D3=80 S3=0 M=ENV3>O3L:30 L1F=SINE"
        " L1R=142 M=LFO1>AMP:22 CUT=104 DRV=0 RV=30",
        "MARIMBA|O1F=SINE O2F=SINE O2M=PM O2P=24 O2L=20 A=0 D=88 S=0 R=70 A2=0 D2=62 S2=0 M=ENV2>O2L:55 CUT=100"
        " DRV=0 RV=25 LEV=100",
        "CELESTA|OCT=1 O1F=SINE O2F=SINE O2M=PM O2P=12 O2L=25 O3F=RIEMANN O3L=12 A=0 D=98 S=0 R=92 A2=0 D2=75 S2=0"
        " M=ENV2>O2L:30 CUT=110 DRV=0 RV=40 LEV=100",
        "HARPSICHORD|O1F=STRING O1X=50 O1Y=60 O1E=CLIP O1W=520 O1V=120 O1D=95 A=0 S=100 R=50 CUT=112 RES=10 DRV=0"
        " RV=25 LEV=100 KA=55",
        "ACCORDION|O1F=SQUARE O1W=300 O2F=SQUARE O2W=300 O2T=15 O2L=90 O3F=SAW O3P=-12 O3L=35 CUT=94 RES=5 A=56 D=80"
        " S=100 R=60 VEL=20 L1F=SINE L1R=140 M=LFO1>AMP:6 RV=20 LEV=65",
        "HARMONICA|O1F=SQUARE O1W=500 O2F=SAW O2L=30 FT=BAND CUT=86 RES=22 A=56 D=85 S=90 R=56 DRV=30 L1F=SINE"
        " L1R=146 M=LFO1>AMP:14 M=VEL>CUT:15 RV=18 LEV=100 KA=50",
        "FINGER BASS|OCT=-2 O1F=STRING O1X=200 O1W=520 O1V=600 O1D=45 O2F=SINE O2L=45 A=0 D=100 S=70 R=52 CUT=78"
        " RES=8 DRV=15",
        "UPRIGHT BASS|OCT=-2 O1F=STRING O1X=230 O1W=430 O1V=760 O1D=30 A=0 S=100 R=56 CUT=70 RES=5 DRV=0 RV=15"
        " LEV=100 KA=65",
        "PAN FLUTE|O1F=SINE O2F=NOISE O2W=1000 O2L=15 O3F=TRI O3P=12 O3L=10 A=62 D=90 S=82 R=78 A2=0 D2=72 S2=0"
        " M=ENV2>O2L:30 L1F=SINE L1R=140 M=LFO1>PITCH:1 CUT=94 RES=0 DRV=0 RV=48",
        "TENOR SAX|OCT=-1 O1F=SAW O2F=SQUARE O2W=400 O2L=40 CUT=80 RES=25 A=50 D=90 S=95 R=58 A2=40 D2=90 S2=60"
        " M=ENV2>CUT:15 M=VEL>CUT:15 DRV=40 L1F=SINE L1R=150 M=LFO1>PITCH:1 RV=22",
        "KALIMBA|O1F=SINE O2F=SINE O2M=PM O2P=24 O2T=35 O2L=15 A=0 D=84 S=0 R=72 A2=0 D2=58 S2=0 M=ENV2>O2L:60"
        " CUT=104 DRV=0 RV=30 LEV=100",
        "TUBULAR BELLS|O1F=SINE O2F=SINE O2M=PM O2P=22 O2T=-31 O2L=45 A=0 D=122 S=0 R=112 A2=0 D2=105 S2=10"
        " M=ENV2>O2L:40 CUT=112 DRV=0 RV=50",
        "STEEL DRUMS|O1F=SINE O2F=SINE O2M=PM O2P=19 O2T=20 O2L=25 O3F=SINE O3P=12 O3L=20 A=0 D=94 S=0 R=72 A2=0"
        " D2=72 S2=0 M=ENV2>O2L:35 CUT=106 DRV=0 RV=28 LEV=100",
        "SITAR|O1F=STRING O1X=40 O1Y=100 O1E=FOLD O1W=660 O1V=180 O1D=100 O2F=SAW O2M=RING O2P=12 O2L=15 A=0 S=100"
        " R=80 CUT=108 RES=15 DRV=0 CHO=20 RV=30 LEV=100 KA=55",
    },
    {   /* slot 2: classic synthesizer sounds */
        "HOOVER BASS|OCT=-1 O1F=SAW O2F=SAW O2P=-12 O2T=12 O2L=70 O3F=SQUARE O3W=350 O3T=-15 O3L=55 CUT=96 RES=10"
        " A=20 D=90 S=100 R=72 GLIDE=55 A2=0 D2=88 S2=0 R2=80 M=ENV2>PITCH:-12 L1F=TRI L1R=118 M=LFO1>O3W:30 CHO=60"
        " CD=80 CR=55 DRV=30",
        "TRANCE SUPERSAW|O1F=SAW O2F=SAW O2T=14 O2L=90 O3F=SAW O3T=-13 O3L=90 O4F=SAW O4P=12 O4T=7 O4L=55 CUT=100"
        " RES=10 A=10 D=100 S=90 R=88 CHO=40 CD=60 DLY=22 DT=105 DF=40 RV=30",
        "ACID BASS|OCT=-2 O1F=SAW FT=LOW24 CUT=50 RES=78 A=0 D=90 S=80 R=40 A2=0 D2=72 S2=0 M=ENV2>CUT:38"
        " M=VEL>CUT:20 GLIDE=30 DRV=45 XT=FUZZ XA=20",
        "REESE BASS|OCT=-2 O1F=SAW O2F=SAW O2T=24 O2L=100 FT=LOW24 CUT=66 RES=15 A=10 D=90 S=100 R=50 L1F=SINE"
        " L1R=95 M=LFO1>CUT:6 DRV=35",
        "WOBBLE BASS|OCT=-2 O1F=SAW O2F=SQUARE O2P=-12 O2L=60 FT=LOW24 CUT=56 RES=45 A=5 D=90 S=100 R=45 L1F=SINE"
        " L1S=1 L1Q=1/8 L1T=NOTE M=LFO1>CUT:35 DRV=50 XT=FUZZ XA=25",
        "FAT LADDER BASS|OCT=-2 O1F=SAW O2F=SQUARE O2P=-12 O2L=60 O3F=SAW O3T=8 O3L=50 FT=LOW24 CUT=58 RES=32 A=0"
        " D=88 S=70 R=45 A2=0 D2=78 S2=10 M=ENV2>CUT:28 GLIDE=20 DRV=30",
        "SYNC LEAD|O1F=SAW O1W=250 O2F=SAW O2T=8 O2L=35 A=8 D=90 S=95 R=70 A2=0 D2=95 S2=20 M=ENV2>O1W:45 L1F=SINE"
        " L1R=148 M=LFO1>PITCH:1 L2F=TRI L2R=100 M=LFO2>O1W:10 GLIDE=25 CUT=104 RES=15 DLY=20 DT=95 DF=30",
        "PWM PAD|O1F=SQUARE O1W=300 O2F=SQUARE O2W=300 O2T=10 O2L=85 CUT=88 RES=10 A=98 D=100 S=90 R=104 L1F=TRI"
        " L1R=104 M=LFO1>O1W:30 L2F=TRI L2R=97 M=LFO2>O2W:-30 CHO=45 CD=55 RV=40",
        "POLY BRASS|O1F=SAW O2F=SAW O2T=12 O2L=85 CUT=62 RES=12 A=42 D=92 S=80 R=72 A2=40 D2=90 S2=35 M=ENV2>CUT:36"
        " M=VEL>CUT:10 CHO=30 RV=22",
        "CHIPTUNE ARP|O1F=SQUARE O1W=500 CUT=127 RES=0 DRV=0 A=0 D=80 S=70 R=40 ARP=1 AR=1/32 AM=UP AS=4 AG=80 VEL=0",
        "STRING MACHINE|O1F=SAW O2F=SQUARE O2P=12 O2L=40 O3F=SAW O3T=-10 O3L=80 CUT=90 RES=0 A=92 D=100 S=95 R=100"
        " CHO=75 CD=85 CR=60 RV=35",
        "FM BELL|OCT=1 O1F=SINE O2F=SINE O2M=PM O2P=22 O2T=-31 O2L=55 A=0 D=108 S=0 R=100 A2=0 D2=95 S2=5"
        " M=ENV2>O2L:35 CUT=112 DRV=0 RV=40 DLY=18 DT=110 DF=35",
        "BELL ARP|O1F=SINE O2F=SINE O2M=PM O2P=22 O2T=-31 O2L=45 O3F=SINE O3P=12 O3L=15 A=0 D=78 S=15 R=96 A2=0"
        " D2=72 S2=0 M=ENV2>O2L:40 ARP=1 AR=1/16 AM=UP-DOWN AS=8 AG=70 CUT=110 DRV=0 DLY=30 DSYNC=1 DDIV=1/8T RV=30",
        "FM BASS|OCT=-2 O1F=SINE O2F=SINE O2M=PM O2L=50 A=0 D=88 S=65 R=45 A2=0 D2=76 S2=10 M=ENV2>O2L:45"
        " M=VEL>O2L:20 CUT=100 RES=0 DRV=25",
        "SYNTH PLUCK|O1F=SAW O2F=SAW O2T=12 O2L=70 CUT=58 RES=30 A=0 D=80 S=0 R=72 A2=0 D2=70 S2=0 M=ENV2>CUT:40"
        " M=VEL>CUT:15 DLY=28 DSYNC=1 DDIV=1/8T DF=40 RV=20 LEV=95",
        "GATED PAD|O1F=SAW O2F=SAW O2T=12 O2L=80 O3F=SQUARE O3P=-12 O3L=40 CUT=84 RES=15 A=60 D=100 S=95 R=80"
        " L1F=SQUARE L1S=1 L1Q=1/16 L1T=FIRST M=LFO1>AMP:-50 CHO=35 RV=30",
        "HOUSE ORGAN|O1F=SINE O2F=SINE O2M=PM O2P=12 O2L=50 O3F=SQUARE O3P=12 O3L=15 A=0 D=82 S=35 R=50 A2=0 D2=70"
        " S2=20 M=ENV2>O2L:25 CUT=100 RES=5 DRV=10 RV=20 VEL=30 LEV=100",
        "RAVE STAB|O1F=SAW O2F=SAW O2P=7 O2L=85 O3F=SAW O3P=12 O3L=70 O4F=SAW O4P=-12 O4L=50 CUT=86 RES=20 A=0 D=86"
        " S=0 R=62 A2=0 D2=72 S2=0 M=ENV2>CUT:25 CHO=25 RV=25",
        "SUB BASS|OCT=-2 O1F=SINE O2F=TRI O2L=20 CUT=80 RES=0 DRV=20 A=5 D=90 S=100 R=45 VEL=25",
        "DEEP BASS|OCT=-2 O1F=SAW O2F=SQUARE O2P=-12 O2L=60 O3F=SAW O3T=8 O3L=45 FT=LOW24 CUT=70 RES=20 A=0 D=92"
        " S=85 R=46 DRV=30 M=VEL>CUT:10",
        "LASER ZAP|OCT=1 O1F=SQUARE O1W=400 O2F=SAW O2M=FEED O2P=7 O2L=30 A=0 D=78 S=0 R=60 A2=0 D2=74 S2=0"
        " M=ENV2>PITCH:45 CUT=110 RES=30 DLY=30 DT=60 DF=50",
        "PORTAMENTO LEAD|O1F=SQUARE O2F=SAW O2T=-6 O2L=50 FT=LOW24 CUT=86 RES=30 A=10 D=90 S=95 R=70 GLIDE=70 A2=10"
        " D2=92 S2=40 M=ENV2>CUT:20 L1F=SINE L1R=148 M=LFO1>PITCH:1 DLY=20 DT=100 DF=30 LEV=65",
        "JUMP BRASS|O1F=SAW O2F=SAW O2T=-9 O2L=85 O3F=SQUARE O3P=-12 O3L=35 CUT=76 RES=15 A=20 D=92 S=88 R=58 A2=10"
        " D2=85 S2=50 M=ENV2>CUT:22 CHO=30 RV=18",
        "SWEEP PAD|O1F=SAW O2F=SAW O2T=11 O2L=80 O3F=SAW O3P=12 O3T=-6 O3L=40 FT=LOW24 CUT=72 RES=30 A=100 D=100"
        " S=95 R=106 L1F=SINE L1R=78 M=LFO1>CUT:16 CHO=40 RV=45",
        "TAPE FLUTE|O1F=SINE O2F=TRI O2P=12 O2L=20 O3F=NOISE O3W=900 O3L=8 CUT=90 RES=0 DRV=0 A=70 D=95 S=85 R=80"
        " L1F=SINE L1R=125 M=LFO1>PITCH:1 L2F=FBM L2R=110 M=LFO2>AMP:10 CHO=20 CR=15 CD=40 RV=30",
        "BERLIN SEQUENCE|OCT=-1 O1F=SAW O2F=SQUARE O2P=12 O2L=30 FT=LOW24 CUT=60 RES=45 A=0 D=78 S=20 R=50 A2=0"
        " D2=70 S2=0 M=ENV2>CUT:30 L1F=SINE L1R=88 M=LFO1>CUT:10 SEQ=1 SS=16 SR=1/16 SN=2 SD=90 SWF=WEIER DLY=30"
        " DSYNC=1 DDIV=1/8T DF=45",
        "SPACE ARP|O1F=TRI O2F=SAW O2P=12 O2T=7 O2L=35 CUT=92 RES=25 A=0 D=82 S=30 R=86 A2=0 D2=80 S2=0"
        " M=ENV2>CUT:20 L1F=SINE L1R=95 M=LFO1>CUT:12 ARP=1 AR=1/16 AM=UP AS=16 AG=55 DLY=40 DSYNC=1 DDIV=1/8T DF=55"
        " RV=45",
        "SYN TOM|O1F=SINE O2F=NOISE O2W=800 O2L=10 A=0 D=84 S=0 R=70 A2=0 D2=78 S2=0 M=ENV2>PITCH:40 CUT=96 RES=10"
        " DRV=20 RV=25",
        "SINE WHISTLE|OCT=1 O1F=SINE A=40 D=90 S=95 R=72 GLIDE=50 L1F=SINE L1R=150 M=LFO1>PITCH:1 CUT=110 DRV=0"
        " DLY=25 DT=120 DF=40 RV=30",
        "UNISON LEAD|O1F=SAW O2F=SAW O2T=18 O2L=90 O3F=SAW O3T=-17 O3L=90 O4F=SQUARE O4P=-12 O4L=40 CUT=96 RES=20"
        " A=5 D=90 S=95 R=66 GLIDE=20 L1F=SINE L1R=148 M=LFO1>PITCH:1 DRV=25 DLY=20 DT=110 DF=30 LEV=65",
        "ACID SEQUENCE|OCT=-2 O1F=SQUARE FT=LOW24 CUT=48 RES=82 A=0 D=88 S=70 R=35 A2=0 D2=68 S2=0 M=ENV2>CUT:40"
        " M=SEQ1>CUT:15 GLIDE=25 DRV=50 XT=FUZZ XA=25 SEQ=1 SS=16 SR=1/16 SN=2 SD=85 SWF=TAKAGI LEV=65",
        "FUNK CLAV|O1F=SQUARE O1W=650 O2F=SAW O2P=12 O2L=25 FT=LOW CUT=78 RES=40 A=0 D=86 S=30 R=40 A2=0 D2=66 S2=0"
        " M=ENV2>CUT:30 M=VEL>CUT:15 DRV=25 LEV=70 KA=50",
    },
    {   /* slot 3: strange sounds, many modulators */
        "MANDELBROT CHOIR|O1F=MANDEL O1D=60 O2F=MANDEL O2Y=30 O2T=9 O2L=70 FT=LOW CUT=84 RES=20 A=100 D=100 S=95"
        " R=106 L1F=SINE L1R=84 M=LFO1>O1Y:6 L2F=TRI L2R=92 M=LFO2>O2Y:-6 L3F=SINE L3R=146 M=LFO3>PITCH:1 A2=105"
        " D2=110 S2=60 M=ENV2>CUT:15 M=KEY>O1D:-10 CHO=50 RV=60 LEV=100",
        "JULIA DRIFT|O1F=JULIA O2F=JULIA O2P=12 O2T=-7 O2L=40 CUT=90 RES=15 A=90 D=100 S=90 R=100 L1F=FBM L1R=80"
        " M=LFO1>O1X:8 L2F=FBM L2R=86 M=LFO2>O1Y:8 L3F=TAKAGI L3R=75 M=LFO3>O2W:20 M=RAND>PAN:30 A2=110 D2=115 S2=0"
        " M=ENV2>O2L:-30 DLY=30 DT=150 DF=50 RV=45",
        "BURNING SHIP|OCT=-1 O1F=SHIP O1D=70 O2F=SAW O2M=FEED O2P=-12 O2L=35 FT=LOW24 CUT=70 RES=40 A=0 D=95 S=80"
        " R=60 A2=0 D2=80 S2=10 M=ENV2>CUT:30 M=ENV2>O1Y:10 L1F=SAW L1S=1 L1Q=1/4 M=LFO1>O2L:30 M=PRESS>DRV:40"
        " DRV=40 XT=FUZZ XA=40",
        "STRANGE ORBIT|O1F=CHAOS O1W=550 O1V=350 O1D=60 O2F=SINE O2L=40 CUT=95 RES=20 A=60 D=100 S=90 R=95 L1F=SINE"
        " L1R=100 M=LFO1>O1W:15 L2F=TRI L2R=88 M=LFO2>O1V:20 M=KEY>O1D:20 M=PRESS>O1W:25 L3F=SINE L3R=144"
        " M=LFO3>PITCH:1 CHO=30 RV=40",
        "CHAOS ENGINE|O1F=CHAOS O1W=800 O1V=500 O1D=80 O1Y=150 O1E=FOLD O2F=SAW O2M=FEED O2P=-5 O2L=50 CUT=85 RES=35"
        " A=10 D=90 S=85 R=60 L1F=STAIRS L1S=1 L1Q=1/8 M=LFO1>O2L:40 M=RAND>CUT:20 L2F=NOISE L2R=140 M=LFO2>O1W:15"
        " A2=0 D2=85 S2=20 M=ENV2>CUT:25 XT=FOLD XA=35 RV=20",
        "CANTOR STAIRCASE|O1F=CANTOR O1W=300 O2F=STAIRS O2P=12 O2L=40 CUT=96 RES=30 A=0 D=88 S=40 R=70 L1F=CANTOR"
        " L1S=1 L1Q=1_BAR M=LFO1>PITCH:12 L2F=STAIRS L2R=130 M=LFO2>O1W:25 A2=0 D2=80 S2=0 M=ENV2>CUT:20 DLY=30"
        " DSYNC=1 DDIV=1/8 DF=45",
        "RING MOD ROBOT|O1F=SAW O2F=SINE O2M=RING O2P=7 O2T=13 O2L=90 FT=BAND CUT=80 RES=30 A=5 D=90 S=90 R=50"
        " L1F=SQUARE L1R=135 M=LFO1>O2P:10 L2F=STAIRS L2S=1 L2Q=1/16 M=LFO2>CUT:15 M=RAND>O2P:15 M=VEL>RES:20 DRV=30"
        " LEV=100",
        "METAL RAIN|OCT=1 O1F=SINE O2F=SINE O2M=RING O2P=17 O2T=-23 O2L=100 O3F=RIEMANN O3L=30 O4F=SINE O4M=PM"
        " O4P=23 O4L=50 A=0 D=82 S=0 R=96 A3=0 D3=70 S3=0 M=ENV3>O4L:40 M=RAND>PITCH:8 M=RAND>PAN:60 M=RAND>CUT:15"
        " CUT=110 DLY=45 DT=170 DF=60 RV=50 ARP=1 AR=1/16 AM=RANDOM AS=16 AG=40",
        "GLASS INSECTS|OCT=2 O1F=RIEMANN O1W=600 O2F=SINE O2M=FEED O2P=19 O2L=60 A=0 D=74 S=0 R=70 L1F=NOISE L1R=175"
        " M=LFO1>PITCH:2 L2F=SQUARE L2R=158 M=LFO2>AMP:-40 L3F=FBM L3R=140 M=LFO3>O2L:30 M=RAND>O1W:30 M=RAND>PAN:70"
        " CUT=115 DLY=35 DT=40 DF=50 RV=40 ARP=1 AR=1/32 AM=RANDOM AS=8 AG=50",
        "BROKEN RADIO|O1F=FBM O1W=700 O2F=NOISE O2W=1000 O2L=35 FT=BAND CUT=90 RES=55 A=20 D=90 S=90 R=60 L1F=NOISE"
        " L1R=130 M=LFO1>CUT:20 L2F=SQUARE L2R=105 M=LFO2>AMP:-35 L3F=FBM L3R=125 M=LFO3>PITCH:3 M=RAND>O2L:30"
        " M=WHEEL>RES:30 XT=CRUSH XA=55 XO=50 LEV=100",
        "BITCRUSH GLITCH|O1F=SQUARE O1W=200 O2F=STAIRS O2M=PM O2P=12 O2L=50 A=0 D=80 S=50 R=40 L1F=STAIRS L1S=1"
        " L1Q=1/16 M=LFO1>O2L:40 L2F=NOISE L2S=1 L2Q=1/32 M=LFO2>PITCH:5 M=RAND>CUT:25 A2=0 D2=70 S2=0 M=ENV2>O1W:40"
        " CUT=100 RES=30 XT=CRUSH XA=70 XO=60 DLY=25 DSYNC=1 DDIV=1/16 DF=40",
        "TIDAL PAD|O1F=TAKAGI O1W=300 O2F=WEIER O2P=7 O2T=6 O2L=60 O3F=SINE O3P=-12 O3L=40 FT=LOW24 CUT=74 RES=30"
        " A=110 D=110 S=95 R=112 L1F=SINE L1R=70 M=LFO1>CUT:20 L2F=TAKAGI L2R=74 M=LFO2>O1W:30 L3F=SINE L3R=66"
        " M=LFO3>O2L:-40 M=LFO1>PAN:50 A2=115 D2=120 S2=50 M=ENV2>O2W:30 CHO=40 RV=60",
        "WARP DRIVE|O1F=SAW O2F=SAW O2T=20 O2L=70 CUT=90 RES=25 A=30 D=95 S=90 R=80 L1F=TRI L1R=125 M=LFO1>WARP:60"
        " L2F=SINE L2R=96 M=LFO2>WARP:30 A2=90 D2=100 S2=0 M=ENV2>PITCH:-20 M=PRESS>WARP:-40 M=KEY>WARP:20 DLY=30"
        " DT=140 DF=60 RV=30 LEV=70",
        "FEEDBACK LOOP|O1F=SINE O2F=SINE O2M=FEED O2P=12 O2L=60 O3F=TRI O3M=FEED O3P=7 O3L=50 O4F=SAW O4M=FEED"
        " O4P=-12 O4L=40 A=10 D=100 S=80 R=80 L1F=SINE L1R=110 M=LFO1>O2L:30 L2F=TRI L2R=100 M=LFO2>O3L:-30 L3F=SAW"
        " L3R=90 M=LFO3>O4L:30 M=VEL>O2L:30 CUT=100 RES=20 RV=25",
        "FRACTAL SEQUENCE|O1F=WEIER O1W=550 O1V=200 O2F=TAKAGI O2P=12 O2L=35 CUT=78 RES=35 A=0 D=80 S=30 R=60 A2=0"
        " D2=72 S2=0 M=ENV2>CUT:30 M=SEQ1>O1W:30 M=SEQ2>CUT:15 L1F=WEIER L1R=95 M=LFO1>O1X:10 SEQ=1 SS=32 SR=1/16"
        " SN=3 SD=80 SWF=JULIA DLY=30 DSYNC=1 DDIV=1/8T DF=50 RV=20",
        "WHALE SONG|OCT=-2 O1F=SINE O2F=TRI O2M=FEED O2P=7 O2L=30 A=105 D=110 S=90 R=115 GLIDE=110 L1F=SINE L1R=85"
        " M=LFO1>PITCH:8 L2F=FBM L2R=80 M=LFO2>O2L:30 A2=110 D2=115 S2=0 M=ENV2>PITCH:15 CUT=70 RES=40 L3F=SINE"
        " L3R=75 M=LFO3>CUT:15 DLY=40 DT=200 DF=65 RV=70",
        "ALIEN TALK|O1F=SAW O2F=SQUARE O2P=-12 O2L=40 FT=BAND CUT=80 RES=60 A=10 D=90 S=90 R=60 L1F=FBM L1R=138"
        " M=LFO1>CUT:22 L2F=STAIRS L2R=140 M=LFO2>RES:-30 M=RAND>CUT:15 L3F=NOISE L3R=135 M=LFO3>PITCH:4"
        " M=PRESS>CUT:20 DRV=30 RV=25 LEV=100",
        "BOWED METAL|O1F=STRING O1X=330 O1W=900 O1V=150 O1D=50 O2F=NOISE O2M=FEED O2L=40 O3F=SINE O3P=19 O3T=-14"
        " O3L=20 A=60 D=100 S=95 R=100 L1F=FBM L1R=120 M=LFO1>O2L:30 M=PRESS>O2L:40 L2F=SINE L2R=95 M=LFO2>O1X:15"
        " M=KEY>O1V:-20 RV=50",
        "BLANCMANGE|O1F=TAKAGI O1W=200 O1V=500 O2F=TAKAGI O2W=600 O2V=300 O2T=8 O2L=60 CUT=95 RES=15 A=40 D=95 S=80"
        " R=80 L1F=TAKAGI L1R=110 M=LFO1>O1V:40 L2F=SINE L2R=104 M=LFO2>O2W:-30 A2=0 D2=95 S2=20 M=ENV2>O1W:30"
        " M=VEL>O2L:30 M=KEY>O1W:-15 CHO=30 RV=30",
        "WEIERSTRASS WIND|O1F=WEIER O1W=900 O1V=600 O1D=90 O2F=NOISE O2W=1000 O2L=40 FT=BAND CUT=86 RES=50 A=100"
        " D=110 S=90 R=112 L1F=FBM L1R=95 M=LFO1>CUT:25 L2F=FBM L2R=88 M=LFO2>O2L:30 L3F=WEIER L3R=82 M=LFO3>O1W:-20"
        " M=LFO2>PAN:50 RV=60 LEV=100",
        "ROSSLER BELLS|O1F=CHAOS O1W=200 O1V=150 O1D=30 O2F=SINE O2M=PM O2P=22 O2T=-31 O2L=40 A=0 D=104 S=0 R=104"
        " A2=0 D2=95 S2=0 M=ENV2>O2L:40 L1F=SINE L1R=100 M=LFO1>O1W:20 M=RAND>O1X:50 M=KEY>O2L:-15 DLY=30 DT=130"
        " DF=50 RV=50 LEV=100",
        "GRANULAR DUST|OCT=1 O1F=NOISE O1W=120 O2F=SINE O2M=RING O2P=12 O2L=70 A=0 D=62 S=0 R=74 L1F=NOISE L1R=170"
        " M=LFO1>O1W:40 M=RAND>PITCH:20 M=RAND>PAN:80 M=RAND>CUT:30 CUT=100 RES=40 ARP=1 AR=1/32 AM=RANDOM AS=32"
        " AG=30 DLY=40 DT=55 DF=55 RV=55 LEV=100",
        "DRUNK ARP|O1F=TRI O2F=SAW O2P=12 O2T=15 O2L=30 CUT=90 RES=25 A=0 D=84 S=30 R=70 A2=0 D2=80 S2=0"
        " M=ENV2>CUT:20 M=RAND>PITCH:2 L1F=FBM L1R=115 M=LFO1>PITCH:2 M=RAND>AMP:-30 L2F=FBM L2R=100 M=LFO2>CUT:15"
        " ARP=1 AR=1/8T AM=RANDOM AS=8 AG=60 DLY=35 DSYNC=1 DDIV=1/4T DF=50",
        "SPECTRAL SHIMMER|OCT=1 O1F=RIEMANN O1W=400 O1D=80 O2F=SINE O2P=19 O2L=25 O3F=SINE O3P=24 O3T=5 O3L=20 A=95"
        " D=110 S=90 R=115 L1F=SINE L1R=150 M=LFO1>O3L:-20 L2F=SINE L2R=158 M=LFO2>O2L:-25 L3F=FBM L3R=100"
        " M=LFO3>O1W:30 M=LFO3>PAN:60 CHO=40 CR=80 RV=80 DLY=30 DT=180 DF=60",
        "GRAVITY WELL|OCT=-1 O1F=SAW O2F=SINE O2M=FEED O2P=-12 O2L=40 FT=LOW24 CUT=80 RES=40 A=0 D=110 S=70 R=100"
        " A3=118 D3=110 S3=100 R3=100 M=ENV3>PITCH:-30 M=ENV3>CUT:-15 A2=100 D2=110 S2=60 M=ENV2>O2L:40 L1F=SINE"
        " L1R=100 M=LFO1>O2P:5 RV=40",
        "CLOCKWORK|OCT=1 O1F=STAIRS O1W=300 O2F=SQUARE O2M=RING O2P=19 O2L=60 A=0 D=60 S=0 R=55 CUT=110 RES=30"
        " L1F=STAIRS L1S=1 L1Q=1/4 M=LFO1>CUT:-15 M=SEQ1>O2P:8 M=RAND>PAN:40 SEQ=1 SS=16 SR=1/16 SN=1 SD=100"
        " SWF=STAIRS DLY=25 DSYNC=1 DDIV=1/16 DF=30 LEV=100",
        "DEEP SPACE|OCT=-1 O1F=FBM O1W=500 O2F=CHAOS O2W=400 O2L=35 O3F=SINE O3P=-12 O3L=40 FT=LOW24 CUT=64 RES=35"
        " A=115 D=115 S=95 R=120 L1F=SINE L1R=72 M=LFO1>CUT:20 L2F=FBM L2R=76 M=LFO2>O2W:30 L3F=SINE L3R=68"
        " M=LFO3>PAN:60 M=WHEEL>O2L:50 CHO=40 CR=20 RV=85 DLY=35 DT=200 DF=70",
        "MUTANT BASS|OCT=-2 O1F=SAW O2F=SQUARE O2M=PM O2P=12 O2L=40 O3F=SAW O3T=15 O3L=60 FT=LOW24 CUT=58 RES=50 A=0"
        " D=90 S=85 R=45 L1F=TAKAGI L1S=1 L1Q=1/8 M=LFO1>CUT:25 L2F=STAIRS L2S=1 L2Q=1/16 M=LFO2>O2L:40 A2=0 D2=70"
        " S2=0 M=ENV2>O1W:40 M=VEL>CUT:15 M=RAND>O3P:5 DRV=50 XT=FOLD XA=30",
        "BEE SWARM|O1F=SAW O2F=SAW O2T=23 O2L=90 O3F=SAW O3T=-27 O3L=90 O4F=SAW O4P=12 O4T=41 O4L=60 FT=BAND CUT=88"
        " RES=30 A=40 D=95 S=90 R=70 L1F=NOISE L1R=150 M=LFO1>PITCH:1 L2F=FBM L2R=145 M=LFO2>O2P:2 L3F=FBM L3R=140"
        " M=LFO3>O3P:-2 M=RAND>PAN:60 M=PRESS>CUT:20 CHO=40 CT=FLANGER LEV=100",
        "HAUNTED MUSICBOX|OCT=1 O1F=SINE O2F=SINE O2M=PM O2P=24 O2T=11 O2L=30 O3F=SINE O3P=12 O3T=-18 O3L=20 A=0"
        " D=98 S=0 R=96 L1F=FBM L1R=95 M=LFO1>PITCH:2 L2F=SINE L2R=110 M=LFO2>O3L:-20 M=RAND>PITCH:1 M=RAND>O2L:20"
        " L3F=TAKAGI L3R=90 M=LFO3>CUT:-15 CUT=100 DLY=40 DT=160 DF=60 RV=65",
        "FRACTAL STORM|O1F=JULIA O2F=SHIP O2M=RING O2L=70 O3F=FBM O3L=40 O4F=WEIER O4M=PM O4L=50 FT=LOW24 CUT=80"
        " RES=45 A=20 D=100 S=85 R=90 L1F=FBM L1R=130 M=LFO1>O1X:20 L2F=NOISE L2R=145 M=LFO2>CUT:25 L3F=JULIA"
        " L3R=120 M=LFO3>O3W:40 M=RAND>O2P:12 A2=0 D2=95 S2=10 M=ENV2>O4L:40 M=PRESS>DRV:40 M=KEY>O1Y:20"
        " M=VEL>RES:20 XT=FUZZ XA=40 DLY=30 DT=120 DF=55 RV=40",
        "INFINITE ZOOM|O1F=WEIER O1W=600 O1V=200 O2F=MANDEL O2L=50 O2T=7 CUT=96 RES=20 A=60 D=110 S=90 R=100 A3=120"
        " D3=110 S3=100 M=ENV3>O1Z:60 M=ENV3>O2Z:40 L1F=SINE L1R=100 M=LFO1>O2Y:8 M=KEY>O1W:-20 L2F=TRI L2R=92"
        " M=LFO2>PAN:40 CHO=30 RV=50",
    },
};

/* the keys of registry values */
static const struct { char k[6]; int16_t id; } FAC_KEY[] = {
    {"OCT", P_OCT}, {"LEV", P_LEVEL}, {"PAN", P_PAN}, {"GLIDE", P_GLIDE}, {"PITCH", P_PITCH}, {"AMP", P_AMP},
    {"WARP", P_WARP}, {"A", P_ATK}, {"D", P_DEC}, {"S", P_SUS}, {"R", P_REL}, {"A2", P_E2A}, {"D2", P_E2D},
    {"S2", P_E2S}, {"R2", P_E2R}, {"A3", P_E3A}, {"D3", P_E3D}, {"S3", P_E3S}, {"R3", P_E3R}, {"CUT", P_CUT},
    {"RES", P_RES}, {"DRV", P_DRIVE}, {"FT", P_FTYPE}, {"DT", P_DTIME}, {"DF", P_DFB}, {"DM", P_DMIX},
    {"DSYNC", P_DSYNC}, {"DDIV", P_DDIV}, {"CT", P_CTYPE}, {"CR", P_CRATE}, {"CD", P_CDEPTH}, {"CM", P_CMIX},
    {"RV", P_RVSEND}, {"XT", P_XTYPE}, {"XA", P_XAMT}, {"XO", P_XTONE}, {"XM", P_XMIX}, {"KA", P_KAMT},
    {"KK", P_KATK}, {"KR", P_KREL}, {"KM", P_KMIX}, {"ARP", P_ARP_ON}, {"AR", P_ADIV}, {"AG", P_AGATE},
    {"AS", P_ASTEPS}, {"AM", P_AORDER}, {"LATCH", P_LATCH}, {"KLOCK", P_KLOCK}, {"SEQ", P_SEQ_ON},
    {"SS", P_SSTEPS}, {"SR", P_SDIV}, {"SN", P_SRANGE}, {"SD", P_SDENS}, {"L1R", P_LRATE}, {"L1S", P_LSYNC},
    {"L1Q", P_LDIV}, {"L1T", P_LRETRIG}, {"L1P", P_LPHASE}, {"L2R", P_L2RATE}, {"L2S", P_L2SYNC},
    {"L2Q", P_L2DIV}, {"L2T", P_L2RETRIG}, {"L2P", P_L2PHASE}, {"L3R", P_L3RATE}, {"L3S", P_L3SYNC},
    {"L3Q", P_L3DIV}, {"L3T", P_L3RETRIG}, {"L3P", P_L3PHASE}, {"O1L", P_OLEV1}, {"O2L", P_OMIX},
    {"O3L", P_OLEV3}, {"O4L", P_OLEV4}, {"O1P", P_OPIT1}, {"O2P", P_O2SEMI}, {"O3P", P_OPIT3}, {"O4P", P_OPIT4},
    {"O1T", P_ODET1}, {"O2T", P_O2DET}, {"O3T", P_ODET3}, {"O4T", P_ODET4}, {"O2M", P_OMODE}, {"O3M", P_OMODE3},
    {"O4M", P_OMODE4},
};
/* the windows' prefixes, and their fields' letters (in WF_ order) */
static const struct { char k[3]; uint8_t pw; } FAC_WIN[] = {
    {"O1", PW_OSC}, {"O2", PW_OSC2}, {"O3", PW_OSC3}, {"O4", PW_OSC4}, {"L1", PW_LFO1}, {"L2", PW_LFO2},
    {"L3", PW_LFO3}, {"AW", PW_ARP}, {"SW", PW_SEQ},
};
static const char FAC_WF[NWF + 1] = "ZXYDWVEF";
static const char *const FAC_SRC[NMS] = {"OFF", "ENV1", "ENV2", "LFO1", "LFO2", "ARP", "SEQ1", "SEQ2", "VEL", "KEY",
                                         "PRESS", "RAND", "WHEEL", "LFO3", "LFO4", "ENV3", "ENV4"};
static int fac_bad;                      /* (the harness) tokens that didn't read, across every recipe made */

static int fac_eq(const char *a, int n, const char *b)   /* a's n letters are b ('_' in a: a space) */
{
    int i;
    for (i = 0; i < n; i++)
        if (!b[i] || (a[i] == '_' ? ' ' : a[i]) != b[i])
            return 0;
    return !b[n];
}

static int fac_find(const char *a, int n, const char *const *list, int cnt)   /* a's index in list (-1) */
{
    int i;
    for (i = 0; i < cnt; i++)
        if (list[i] && fac_eq(a, n, list[i]))
            return i;
    return -1;
}

static int fac_key(const char *a, int n, int *pw, int *wf)   /* a registry ID, or a window field (-1, *pw, *wf) */
{
    int i;
    *pw = -1;
    if (n == 3)
        for (i = 0; i < (int)(sizeof FAC_WIN / sizeof FAC_WIN[0]); i++)
            if (a[0] == FAC_WIN[i].k[0] && a[1] == FAC_WIN[i].k[1]) {
                int f;
                for (f = 0; f < NWF; f++)
                    if (a[2] == FAC_WF[f]) {
                        *pw = FAC_WIN[i].pw;
                        *wf = f;
                        return P_WIN(*pw, f);
                    }
            }
    for (i = 0; i < (int)(sizeof FAC_KEY / sizeof FAC_KEY[0]); i++)
        if (fac_eq(a, n, FAC_KEY[i].k))
            return FAC_KEY[i].id;
    return -1;
}

static int fac_num(const char *a, int n, int *v)   /* a whole number, signed; 1: it was one */
{
    int i = 0, s = 1, x = 0;
    if (n > 0 && (a[0] == '-' || a[0] == '+'))
        s = a[i++] == '-' ? -1 : 1;
    if (i >= n)
        return 0;
    for (; i < n; i++) {
        if (a[i] < '0' || a[i] > '9')
            return 0;
        x = x * 10 + a[i] - '0';
    }
    *v = s * x;
    return 1;
}

static int fac_value(int id, int pw, int wf, const char *a, int n, int *v)   /* a key's value; 1: it read */
{
    int k = -1;
    if (fac_num(a, n, v))
        return 1;
    if (pw >= 0 && wf == WF_FUNC)
        k = fac_find(a, n, FR_SHORT, FR_NFUNC);
    else if (pw >= 0 && wf == WF_EDGE)
        k = fac_find(a, n, FR_EDGE_NAME, FR_NEDGE);
    else if (pw < 0 && REG[id].fmt == F_LIST && REG[id].list)
        k = fac_find(a, n, REG[id].list, REG[id].hi + 1);
    else if (pw < 0 && REG[id].fmt == F_DIV)
        k = fac_find(a, n, SYN_DIV_NAME, SYN_NDIV);
    else if (pw < 0 && REG[id].fmt == F_LDIV)
        k = fac_find(a, n, SYN_LDIV_NAME, SYN_NLDIV);
    if (k < 0)
        return 0;
    *v = k;
    return 1;
}

static void fac_view(fr_view_t *w, int wf, int v)   /* a window's field, in the recipes' units */
{
    switch (wf) {
    case WF_FUNC: fr_defaults(w, v < 0 ? 0 : v >= FR_NFUNC ? FR_NFUNC - 1 : v); break;
    case WF_ZOOM: w->zoom = (int16_t)clampi(v, fr_zoom_min(w->func), fr_zoom_max(w->func)); break;
    case WF_X: w->x = (uint32_t)((v % 1000 + 1000) % 1000) * 4294967u; break;   /* (thousandths of 2^32) */
    case WF_Y: w->y = (float)v * 0.01f; break;
    case WF_DETAIL: w->detail = (uint8_t)clampi(v, 0, FR_DETAIL_MAX); break;
    case WF_MORPH: w->morph = (uint16_t)clampi(v, 0, FR_MORPH_MAX); break;
    case WF_MORPH2: w->morph2 = (uint16_t)clampi(v, 0, FR_MORPH_MAX); break;
    default: w->edge = (uint8_t)clampi(v, 0, FR_NEDGE - 1); break;
    }
}

static int fac_row(const char *a, int n, pre_row_t *r)   /* SRC>DST:depth; 1: it read */
{
    int i = 0, j, src, dst, pw, wf, d;
    while (i < n && a[i] != '>')
        i++;
    for (j = i; j < n && a[j] != ':'; j++)
        ;
    if (i >= n || j >= n)
        return 0;
    src = fac_find(a, i, FAC_SRC, NMS);
    dst = fac_key(a + i + 1, j - i - 1, &pw, &wf);
    if (src <= 0 || dst < 0 || REG[dst].cls == MOD_NONE || !fac_num(a + j + 1, n - j - 1, &d))
        return 0;
    r->src = (uint8_t)src;
    r->dst_lo = (uint8_t)(dst & 0xFF);
    r->dst_hi = (uint8_t)(dst >> 8);
    r->depth = (int8_t)clampi(d, -100, 100);
    return 1;
}

/* slot g's (0..2) preset n (0..31), as its recipe makes it */
static void fac_named(preset_t *p, int g, int n)
{
    const char *s = FAC_SOUND[g][n % NPRESETS];
    char name[PRE_NAME + 1];
    fr_view_t w[NPW];
    int i, rows = 1, vel = 50;
    pre_init_eng(p, ENG_FRACTAL);
    {                                    /* (Appendix T.3) a sequence of its own (the recipe's SEQ keys win) */
        uint32_t rng = f_hash(fac_seed ^ ((uint32_t)(g + 1) * 0x7FEB352Du) ^ ((uint32_t)(n + 1) * 0x846CA68Bu));
        if (!rng)
            rng = 1u;
        pre_random_seq(p, &rng);
    }
    for (i = 0; s[i] && s[i] != '|' && i < PRE_NAME; i++)
        name[i] = s[i];
    name[i] = 0;
    pre_name(p, name);
    while (*s && *s != '|')
        s++;
    for (i = 0; i < NPW; i++)
        pre_view_get(p, i, &w[i]);
    while (*s) {
        const char *t, *e;
        int kn, id, pw, wf, v;
        while (*s == '|' || *s == ' ')
            s++;
        if (!*s)
            break;
        for (t = s; *t && *t != ' '; t++)
            ;
        for (e = s; e < t && *e != '='; e++)
            ;
        kn = (int)(e - s);
        if (e >= t) {
            fac_bad++;
        } else if (kn == 1 && s[0] == 'M') {
            pre_row_t r;
            if (rows < PRE_ROWS && fac_row(e + 1, (int)(t - e - 1), &r))
                pre_row_put(p, rows++, &r);
            else
                fac_bad++;
        } else if (kn == 3 && fac_eq(s, 3, "VEL")) {
            if (fac_num(e + 1, (int)(t - e - 1), &v))
                vel = clampi(v, 0, 100);
            else
                fac_bad++;
        } else if (kn == 3 && (fac_eq(s, 3, "DLY") || fac_eq(s, 3, "CHO"))) {   /* on, and its MIX */
            int d = s[0] == 'D';
            if (fac_num(e + 1, (int)(t - e - 1), &v)) {
                p->val[d ? P_DLY_ON : P_CHO_ON] = v > 0;
                p->val[d ? P_DMIX : P_CMIX] = (int16_t)par_clamp(d ? P_DMIX : P_CMIX, v);
            } else
                fac_bad++;
        } else if ((id = fac_key(s, kn, &pw, &wf)) < 0 || !fac_value(id, pw, wf, e + 1, (int)(t - e - 1), &v)) {
            fac_bad++;
        } else if (pw >= 0) {
            fac_view(&w[pw], wf, v);
        } else {
            p->val[id] = (int16_t)par_clamp(id, v);
        }
        s = t;
    }
    for (i = 0; i < NPW; i++)
        pre_view_put(p, i, &w[i]);
    if (vel > 0)                         /* row 1: VEL -> AMP, every sound velocity sensitive (as Appendix N.7's) */
        row_set(p, 0, MS_VEL, P_AMP, vel);
    else {                               /* none: the rows move up one */
        pre_row_t r;
        for (i = 1; i < rows; i++) {
            pre_row_get(p, i, &r);
            pre_row_put(p, i - 1, &r);
        }
        row_clear(p, rows - 1);
    }
    pre_seal(p);
}
