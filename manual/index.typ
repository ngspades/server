// The landing page (HTML only)
#import "/template.typ": *
#import "/chapters.typ": chapters
#chapter-page("index", "ngspades-server manual")[
  The documentation of *ngspades-server*, the game server of Nexgen Spades: the user manual (install it, configure it, run it for a community), the Lua plugin reference (plugins and game modes), and the notes on hosting, the remote console, the bots and the 0.75 profile. This server implements the protocol; the protocol itself (wire format, and how to write a client or another server) is documented in its own repository: #link(u-protocol)[ngspades.github.io/protocol] (#link(u-protocol-repo)[github.com/ngspades/protocol]).

  #html.elem("div", attrs: (class: "cards"))[
    #for c in chapters {
      html.elem("a", attrs: (class: "card", href: c.file + ".html"))[
        #html.elem("b")[#c.part]
        #c.title
      ]
    }
  ]

  == The organization and its repositories

  #wide-table(
    (auto, 1fr),
    table.header([*Where*], [*What*]),
    [#link(u-org)[github.com/ngspades]], [The organization: every repository below, and the project's releases.],
    [#link(u-site)[ngspades.obex.pw]], [Nexgen Spades, the game: news, the server list and the browser game.],
    [#link(u-client)[shoot-and-destroy-c-client]], [The game client (the listen server's other half): plays protocol 1.0 and the classic 0.75 servers.],
    [#link(u-protocol)[ngspades.github.io/protocol]], [The protocol documentation: 0.75/0.76, protocol 1.0, the extensions, the master and the ping formats.],
    [#link(u-maps)[maps]], [Every map the server plays, as ngmap; the server downloads the ones its rotation lacks from here.],
    [#link(u-plugins)[plugins]], [Lua plugins and game modes for the server, with their API note.],
    [#link(u-master)[master-server]], [The public list our servers announce on (in the shipped config: `master.shootanddestroy.obex.pw`).],
    [#link(u-sadctl)[sadctl]], [Creates and manages server instances on one machine, and talks to the remote console.],
    [#link(u-ngnet)[ngnet]], [The transport library (in `common/ngnet` here): WebRTC browsers, the master client, rooms by join code.],
    [#link(u-atyha)[ngspades.github.io/atyha]], [Atyha: the rooms-by-code signalling behind a match's join code (#link(u-atyha-repo)[source]).],
    [#link("https://github.com/ngspades/assets")[assets]], [The game's shared assets.],
  )

  #html.elem("div", attrs: (class: "pdfs"))[
    Offline: #link("ngspades-server-manual.pdf")[the full manual as one PDF]. Source: #repo("manual/")[the `manual/` folder of github.com/ngspades/server] (run `make site` there). Plugins: #link(u-plugins)[github.com/ngspades/plugins].
  ]
]
