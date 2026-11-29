// The landing page (HTML only)
#import "/template.typ": *
#import "/chapters.typ": chapters
#chapter-page("index", "ngspades-server manual")[
  The documentation of *ngspades-server*, the game server of Nexgen Spades: the user manual (install it, configure it, run it for a community), the Lua plugin reference (plugins and game modes), and the notes on hosting, the remote console, the bots and the 0.75 profile. This server implements the protocol; the protocol itself (wire format, and how to write a client or another server) is documented in its own repository: #link("https://ngspades.github.io/protocol/")[ngspades.github.io/protocol].

  #html.elem("div", attrs: (class: "cards"))[
    #for c in chapters {
      html.elem("a", attrs: (class: "card", href: c.file + ".html"))[
        #html.elem("b")[#c.part]
        #c.title
      ]
    }
  ]

  #html.elem("div", attrs: (class: "pdfs"))[
    Offline: #link("ngspades-server-manual.pdf")[the full manual as one PDF]. Source: #link("https://github.com/ngspades/server")[github.com/ngspades/server], in the `manual/` folder. Plugins: #link("https://github.com/ngspades/plugins")[github.com/ngspades/plugins].
  ]
]
