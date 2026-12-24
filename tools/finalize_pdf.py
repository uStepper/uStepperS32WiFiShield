#!/usr/bin/env python3
"""Finalise a uStepper PDF: metadata, bookmarks, links (idempotent).

Usage:
  python finalize_pdf.py --pdf out.pdf --title "Document title" \
      --subject "One-line subject" --keywords "uStepper, ..." \
      --toc toc.json [--links links.json] [--author "Mogens Groth Nicolaisen"]

toc.json:   [[1, "Cover", 1], [1, "01 — Overview", 2], ...]
links.json: {"github.com/uStepper/uStepperS32": "https://github.com/uStepper/uStepperS32", ...}
"""
import argparse, json, os, re
from pathlib import Path
import fitz

AUTHOR = "Mogens Groth Nicolaisen"
CREATOR = "uStepper ApS"

def load_json_arg(v):
    if not v:
        return None
    p = Path(v)
    if p.exists():
        return json.loads(p.read_text(encoding="utf-8"))
    return json.loads(v)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pdf", required=True)
    ap.add_argument("--title", required=True)
    ap.add_argument("--subject", default="")
    ap.add_argument("--keywords", default="uStepper")
    ap.add_argument("--toc")
    ap.add_argument("--links")
    ap.add_argument("--author", default=AUTHOR)
    ap.add_argument("--creator", default=CREATOR)
    ap.add_argument("--lang", default="en-GB")
    ap.add_argument("--output")
    args = ap.parse_args()

    pdf = Path(args.pdf)
    doc = fitz.open(str(pdf))
    toc = load_json_arg(args.toc)
    links = load_json_arg(args.links)

    doc.set_metadata({
        "title": args.title, "author": args.author, "subject": args.subject,
        "keywords": args.keywords, "creator": args.creator,
        "producer": "HTML/CSS → Chromium → PyMuPDF",
    })
    try:
        doc.xref_set_key(doc.pdf_catalog(), "Lang", f"({args.lang})")
    except Exception:
        pass

    if links:
        n = 0
        for page in doc:
            for old in page.get_links():
                page.delete_link(old)
            for term, uri in links.items():
                for rect in page.search_for(term):
                    page.insert_link({"kind": fitz.LINK_URI, "from": rect + (-0.8, -0.8, 0.8, 0.8), "uri": uri})
                    n += 1
        print("links:", n)

    if toc:
        doc.set_toc(toc)

    out = Path(args.output) if args.output else pdf
    tmp = out.with_suffix(".tmp.pdf")
    doc.save(str(tmp), garbage=3, deflate=True)
    doc.close()
    os.replace(tmp, out)
    d = fitz.open(str(out))
    print(f"finalised {out.name}: {len(d)} pages, {len(d.get_toc())} bookmarks, author={d.metadata.get('author')!r}, "
          f"{out.stat().st_size/1048576:.2f} MB")
    d.close()

if __name__ == "__main__":
    main()
