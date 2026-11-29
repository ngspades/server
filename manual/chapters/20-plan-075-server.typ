#import "/template.typ": *
#import "@preview/cmarker:0.1.6"
// a link to another note is a page link in the HTML and plain text in a PDF
#show link: it => context {
  if type(it.dest) == str and it.dest.ends-with(".html") and target() != "html" { it.body } else { it }
}
// the note is docs/plan-075-server.md, copied to gen/md by tools/gen_docs.py
#cmarker.render(read("/gen/md/20-plan-075-server.md"), h1-level: 1)
