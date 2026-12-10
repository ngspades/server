// The whole manual as one PDF
#import "/template.typ": *
#import "/chapters.typ": chapters
#set document(title: "ngspades-server manual")
#set page(paper: "a4", margin: 2cm)
#align(center + horizon)[
  #text(size: 30pt, weight: "bold", fill: accent)[ngspades-server]
  #v(0.3em)
  #text(size: 20pt)[User manual and Lua plugin reference]
  #v(2em)
  #text(fill: muted)[#link(u-manual)[ngspades.github.io/server]]
  #v(1em)
  #text(size: 11pt)[Source: #link("https://github.com/ngspades/server")[github.com/ngspades/server]]
]
#pagebreak()
#outline(depth: 2, indent: 1em)
#v(1em)
#block(width: 100%, inset: 8pt, stroke: 0.4pt + rgb("#cfc8bd"))[
  *Elsewhere in the ngspades organization* (#link(u-org)[github.com/ngspades]):
  #link(u-site)[Nexgen Spades, the game] ·
  #link(u-protocol)[protocol documentation] ·
  #link(u-client)[the client] ·
  #link(u-maps)[maps] ·
  #link(u-plugins)[plugins] ·
  #link(u-master)[master server] ·
  #link(u-sadctl)[sadctl] ·
  #link(u-ngnet)[ngnet] ·
  #link(u-atyha)[Atyha]
]
#pagebreak()
#set heading(numbering: "1.1")
#show: body => paged-page("User manual", body)
#for c in chapters {
  heading(level: 1)[#c.title]
  include "/chapters/" + c.file + ".typ"
}
