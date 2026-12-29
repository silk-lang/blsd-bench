//! Templates (spec/m2.md section 8): compiled once per build into a node
//! tree, checked against the scope schemas, rendered with a scope stack.

use std::collections::HashMap;

use crate::diag::{Category, Result, SiteError};
use crate::escape::escape_into;
use crate::text::{is_name, Span};

#[derive(Clone, Debug)]
pub enum TNode {
    Lit(Span),
    Var { name: Vec<u8>, off: usize },
    If { name: Vec<u8>, off: usize, then: Vec<TNode>, els: Vec<TNode> },
    Each { name: Vec<u8>, off: usize, body: Vec<TNode> },
    /// `target` is the template index, or `None` if there is no such
    /// template (an error once a checked template reaches it).
    Partial { name: Vec<u8>, off: usize, target: Option<usize> },
}

#[derive(Clone, Debug)]
pub struct Template {
    pub name: Vec<u8>,
    /// `templates/NAME.html`, for diagnostics.
    pub path: Vec<u8>,
    pub source: Vec<u8>,
    pub nodes: Vec<TNode>,
}

impl Template {
    pub fn is_partial(&self) -> bool {
        self.name.first() == Some(&b'_')
    }
}

fn is_ident(s: &[u8]) -> bool {
    match s.split_first() {
        Some((&c, rest)) => {
            (c.is_ascii_lowercase() || c == b'_')
                && rest.iter().all(|&b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'_')
        }
        None => false,
    }
}

fn trim_spaces(t: &[u8]) -> &[u8] {
    let a = t.iter().take_while(|&&b| b == b' ').count();
    let b = t[a..].iter().rev().take_while(|&&b| b == b' ').count();
    &t[a..t.len() - b]
}

fn find(data: &[u8], pat: &[u8; 2], from: usize) -> Option<usize> {
    data.get(from..)?.windows(2).position(|w| w == pat).map(|i| from + i)
}

enum Open {
    If { name: Vec<u8>, off: usize, then: Vec<TNode>, in_else: bool },
    Each { name: Vec<u8>, off: usize },
}

/// Parse template syntax. Partial targets are resolved later.
pub fn parse(source: Vec<u8>, name: Vec<u8>, path: Vec<u8>) -> Result<Template> {
    let data = &source[..];
    let err = |off| Err(SiteError::new(Category::Template, &path, off));
    // Stack of open blocks; each has the node list being filled.
    let mut stack: Vec<(Open, Vec<TNode>)> = Vec::new();
    let mut root: Vec<TNode> = Vec::new();
    let mut pos = 0;
    while let Some(i) = find(data, b"{{", pos) {
        let Some(k) = find(data, b"}}", i + 2) else {
            return err(i);
        };
        let s = trim_spaces(&data[i + 2..k]);
        let cur = match stack.last_mut() {
            Some((_, v)) => v,
            None => &mut root,
        };
        if pos < i {
            cur.push(TNode::Lit(Span::new(pos, i)));
        }
        if s == b"else" {
            match stack.last_mut() {
                Some((Open::If { then, in_else: in_else @ false, .. }, v)) => {
                    *then = std::mem::take(v);
                    *in_else = true;
                }
                _ => return err(i),
            }
        } else if s == b"/if" || s == b"/each" {
            let node = match stack.pop() {
                Some((Open::If { name, off, then, in_else }, v)) if s == b"/if" => {
                    let (then, els) = if in_else { (then, v) } else { (v, Vec::new()) };
                    TNode::If { name, off, then, els }
                }
                Some((Open::Each { name, off }, v)) if s == b"/each" => TNode::Each { name, off, body: v },
                _ => return err(i),
            };
            match stack.last_mut() {
                Some((_, v)) => v.push(node),
                None => root.push(node),
            }
        } else if s.starts_with(b"#if ") || s.starts_with(b"#each ") {
            let is_if = s.starts_with(b"#if ");
            let name = trim_spaces(&s[if is_if { 4 } else { 6 }..]);
            if !is_ident(name) {
                return err(i);
            }
            let name = name.to_vec();
            let open = if is_if {
                Open::If { name, off: i, then: Vec::new(), in_else: false }
            } else {
                Open::Each { name, off: i }
            };
            stack.push((open, Vec::new()));
        } else if let Some(rest) = s.strip_prefix(b">") {
            let pname = trim_spaces(rest);
            if !is_name(pname) {
                return err(i);
            }
            cur.push(TNode::Partial { name: pname.to_vec(), off: i, target: None });
        } else if is_ident(s) {
            cur.push(TNode::Var { name: s.to_vec(), off: i });
        } else {
            return err(i);
        }
        pos = k + 2;
    }
    if let Some((open, _)) = stack.last() {
        let off = match open {
            Open::If { off, .. } | Open::Each { off, .. } => *off,
        };
        return err(off);
    }
    if pos < data.len() {
        root.push(TNode::Lit(Span::new(pos, data.len())));
    }
    Ok(Template { name, path, source, nodes: root })
}

// ---------------------------------------------------------------- schemas

#[derive(Clone, Copy, Debug)]
pub enum Ty {
    Str,
    Frag,
    List(&'static [(&'static [u8], Ty)]),
}

pub type Schema = [(&'static [u8], Ty)];

pub static TAG_ITEM: [(&[u8], Ty); 1] = [(b"name", Ty::Str)];
pub static PAGE_SCOPE: [(&[u8], Ty); 9] = [
    (b"site_title", Ty::Str),
    (b"base_url", Ty::Str),
    (b"root", Ty::Str),
    (b"url", Ty::Str),
    (b"title", Ty::Str),
    (b"weight", Ty::Str),
    (b"body", Ty::Frag),
    (b"toc", Ty::Frag),
    (b"tags", Ty::List(&TAG_ITEM)),
];
pub static NAV_ITEM: [(&[u8], Ty); 5] = [
    (b"title", Ty::Str),
    (b"url", Ty::Str),
    (b"depth", Ty::Str),
    (b"weight", Ty::Str),
    (b"tags", Ty::List(&TAG_ITEM)),
];
pub static NAV_SCOPE: [(&[u8], Ty); 4] =
    [(b"site_title", Ty::Str), (b"base_url", Ty::Str), (b"root", Ty::Str), (b"pages", Ty::List(&NAV_ITEM))];

fn lookup_ty(scopes: &[&'static Schema], name: &[u8]) -> Option<Ty> {
    scopes.iter().rev().find_map(|sc| sc.iter().find(|(n, _)| *n == name).map(|(_, t)| *t))
}

/// All templates of a site, sorted by name.
#[derive(Debug, Default)]
pub struct Templates {
    pub list: Vec<Template>,
    pub by_name: HashMap<Vec<u8>, usize>,
}

impl Templates {
    /// Takes templates in name order; resolves partial targets.
    pub fn new(list: Vec<Template>) -> Templates {
        let by_name: HashMap<Vec<u8>, usize> = list.iter().enumerate().map(|(i, t)| (t.name.clone(), i)).collect();
        let mut ts = Templates { list, by_name };
        fn resolve(nodes: &mut [TNode], by_name: &HashMap<Vec<u8>, usize>) {
            for nd in nodes {
                match nd {
                    TNode::If { then, els, .. } => {
                        resolve(then, by_name);
                        resolve(els, by_name);
                    }
                    TNode::Each { body, .. } => resolve(body, by_name),
                    TNode::Partial { name, target, .. } => *target = by_name.get(name).copied(),
                    _ => {}
                }
            }
        }
        for t in &mut ts.list {
            resolve(&mut t.nodes, &ts.by_name);
        }
        ts
    }

    pub fn index(&self, name: &[u8]) -> Option<usize> {
        self.by_name.get(name).copied()
    }

    /// A name a page may select with `template:`.
    pub fn is_page_template(&self, name: &[u8]) -> bool {
        name != b"nav" && name.first() != Some(&b'_') && self.by_name.contains_key(name)
    }

    /// Check every non-partial template in name order in its scope.
    pub fn check(&self) -> Result<()> {
        for (i, t) in self.list.iter().enumerate() {
            if t.is_partial() {
                continue;
            }
            let scope: &'static Schema = if t.name == b"nav" { &NAV_SCOPE } else { &PAGE_SCOPE };
            let mut scopes = vec![scope];
            let mut chain = vec![i];
            self.check_nodes(i, &t.nodes, &mut scopes, &mut chain)?;
        }
        Ok(())
    }

    fn check_nodes(&self, ti: usize, nodes: &[TNode], scopes: &mut Vec<&'static Schema>, chain: &mut Vec<usize>) -> Result<()> {
        let path = &self.list[ti].path;
        let err = |c, off| Err(SiteError::new(c, path, off));
        for nd in nodes {
            match nd {
                TNode::Lit(_) => {}
                TNode::Var { name, off } => {
                    if !matches!(lookup_ty(scopes, name), Some(Ty::Str | Ty::Frag)) {
                        return err(Category::Template, *off);
                    }
                }
                TNode::If { name, off, then, els } => {
                    if lookup_ty(scopes, name).is_none() {
                        return err(Category::Template, *off);
                    }
                    self.check_nodes(ti, then, scopes, chain)?;
                    self.check_nodes(ti, els, scopes, chain)?;
                }
                TNode::Each { name, off, body } => {
                    let Some(Ty::List(item)) = lookup_ty(scopes, name) else {
                        return err(Category::Template, *off);
                    };
                    scopes.push(item);
                    let r = self.check_nodes(ti, body, scopes, chain);
                    scopes.pop();
                    r?;
                }
                TNode::Partial { off, target, .. } => {
                    let Some(t) = *target else {
                        return err(Category::Template, *off);
                    };
                    if chain.contains(&t) {
                        return err(Category::TemplateCycle, *off);
                    }
                    chain.push(t);
                    let r = self.check_nodes(t, &self.list[t].nodes, scopes, chain);
                    chain.pop();
                    r?;
                }
            }
        }
        Ok(())
    }

    /// Render template `ti` with `scope` as the outermost scope.
    pub fn render<'a>(&self, ti: usize, scope: &'a Scope<'a>, out: &mut Vec<u8>) {
        let mut scopes: Vec<&'a Scope<'a>> = vec![scope];
        self.render_nodes(ti, &self.list[ti].nodes, &mut scopes, out);
    }

    fn render_nodes<'a>(&self, ti: usize, nodes: &[TNode], scopes: &mut Vec<&'a Scope<'a>>, out: &mut Vec<u8>) {
        let src = &self.list[ti].source;
        for nd in nodes {
            match nd {
                TNode::Lit(s) => out.extend_from_slice(s.of(src)),
                TNode::Var { name, .. } => match lookup(scopes, name) {
                    Val::Str(v) => escape_into(out, v),
                    Val::Frag(v) => out.extend_from_slice(v),
                    Val::List(_) => {}
                },
                TNode::If { name, then, els, .. } => {
                    let yes = match lookup(scopes, name) {
                        Val::Str(v) | Val::Frag(v) => !v.is_empty(),
                        Val::List(l) => !l.is_empty(),
                    };
                    self.render_nodes(ti, if yes { then } else { els }, scopes, out);
                }
                TNode::Each { name, body, .. } => {
                    if let Val::List(items) = lookup(scopes, name) {
                        for item in items.iter() {
                            scopes.push(item);
                            self.render_nodes(ti, body, scopes, out);
                            scopes.pop();
                        }
                    }
                }
                TNode::Partial { target, .. } => {
                    if let Some(t) = *target {
                        self.render_nodes(t, &self.list[t].nodes, scopes, out);
                    }
                }
            }
        }
    }
}

// ---------------------------------------------------------------- values

#[derive(Clone, Copy, Debug)]
pub enum Val<'a> {
    /// Escaped when inserted.
    Str(&'a [u8]),
    /// Inserted unchanged.
    Frag(&'a [u8]),
    List(&'a [Scope<'a>]),
}

/// One scope level: field names and values.
#[derive(Clone, Debug, Default)]
pub struct Scope<'a> {
    pub fields: Vec<(&'static [u8], Val<'a>)>,
}

fn lookup<'a>(scopes: &[&'a Scope<'a>], name: &[u8]) -> Val<'a> {
    for sc in scopes.iter().rev() {
        if let Some((_, v)) = sc.fields.iter().find(|(n, _)| *n == name) {
            return *v;
        }
    }
    // Checked templates only reference defined names.
    Val::Str(b"")
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tpl(src: &[u8]) -> std::result::Result<Template, (Category, usize)> {
        parse(src.to_vec(), b"t".to_vec(), b"t".to_vec()).map_err(|e| (e.category, e.offset))
    }

    #[test]
    fn syntax() {
        assert!(tpl(b"a{{ title }}{{#if  x}}{{else}}{{/if}}{{#each tags}}{{name}}{{/each}}{{>_p}}{{> a-b }}").is_ok());
        assert_eq!(tpl(b"{{#if x}}{{else}}{{else}}{{/if}}").err(), Some((Category::Template, 17)));
        assert_eq!(tpl(b"{{#if x}}{{/each}}").err(), Some((Category::Template, 9)));
        assert_eq!(tpl(b"x{{#each y}}{{#if x}}").err(), Some((Category::Template, 12)));
        assert_eq!(tpl(b"{{title}").err(), Some((Category::Template, 0)));
        assert_eq!(tpl(b"{{#if}}{{/if}}").err(), Some((Category::Template, 0)));
        assert_eq!(tpl(b"{{Title}}").err(), Some((Category::Template, 0)));
    }

    #[test]
    fn render_scopes() {
        let t = tpl(b"{{#each tags}}[{{name}}|{{title}}]{{else}}{{/each}}").err();
        assert_eq!(t, Some((Category::Template, 34)));
        let t = tpl(b"<{{title}}>{{#each tags}}[{{name}}{{#if body}}!{{/if}}]{{/each}}{{body}}").unwrap();
        let ts = Templates::new(vec![t]);
        let tags = [Scope { fields: vec![(b"name", Val::Str(b"a&"))] }, Scope { fields: vec![(b"name", Val::Str(b"b"))] }];
        let root = Scope { fields: vec![(b"title", Val::Str(b"<T>")), (b"body", Val::Frag(b"<b>")), (b"tags", Val::List(&tags))] };
        let mut out = Vec::new();
        ts.render(0, &root, &mut out);
        assert_eq!(out, b"<&lt;T&gt;>[a&amp;!][b!]<b>".to_vec());
    }
}
