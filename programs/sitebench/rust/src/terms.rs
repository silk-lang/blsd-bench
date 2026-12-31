//! Words: each one is kept once for the whole build and has a number, which
//! stands for it in the counts of the pages.

use std::borrow::Cow;

use crate::text::FnvMap;

/// How often a page has a word.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TermCount {
    pub word: u32,
    pub count: u32,
}

/// The words of all pages, those of the cache included.
#[derive(Debug, Default)]
pub struct Vocabulary<'a> {
    numbers: FnvMap<Cow<'a, [u8]>, u32>,
    /// Per word, where it is in the counts of the page that had it last.
    places: Vec<u32>,
}

impl<'a> Vocabulary<'a> {
    fn insert(&mut self, word: Cow<'a, [u8]>) -> u32 {
        let next = self.places.len() as u32;
        let number = *self.numbers.entry(word).or_insert(next);
        if number == next {
            self.places.push(0);
        }
        number
    }

    /// The number of a word of the cache.
    pub fn number(&mut self, word: &'a [u8]) -> u32 {
        self.insert(Cow::Borrowed(word))
    }

    /// Count `word` in `terms`, the counts of one page.
    pub fn count(&mut self, terms: &mut Vec<TermCount>, word: &[u8]) {
        let number = match self.numbers.get(word) {
            Some(&n) => n,
            None => self.insert(Cow::Owned(word.to_vec())),
        };
        let place = &mut self.places[number as usize];
        match terms.get_mut(*place as usize) {
            Some(t) if t.word == number => t.count += 1,
            _ => {
                *place = terms.len() as u32;
                terms.push(TermCount { word: number, count: 1 });
            }
        }
    }

    /// All words by number.
    pub fn words(&self) -> Vec<&[u8]> {
        let mut words: Vec<&[u8]> = vec![b""; self.places.len()];
        for (word, &number) in &self.numbers {
            words[number as usize] = word;
        }
        words
    }
}

/// Finds the words whose count is not the same as before for some page.
pub struct Changes {
    /// Per word, its count in the old version of the page.
    before: Vec<u32>,
    changed: Vec<bool>,
}

impl Changes {
    pub fn new(words: usize) -> Changes {
        Changes { before: vec![0; words], changed: vec![false; words] }
    }

    /// Compare the counts of one page; there are none if it is new or gone.
    pub fn compare(&mut self, old: &[TermCount], new: &[TermCount]) {
        for t in old {
            self.before[t.word as usize] = t.count;
        }
        for t in new {
            let before = std::mem::take(&mut self.before[t.word as usize]);
            if before != t.count {
                self.changed[t.word as usize] = true;
            }
        }
        // What is left is no longer in the page.
        for t in old {
            if std::mem::take(&mut self.before[t.word as usize]) != 0 {
                self.changed[t.word as usize] = true;
            }
        }
    }

    pub fn total(&self) -> u64 {
        self.changed.iter().filter(|&&c| c).count() as u64
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn counts_and_changes() {
        let mut v = Vocabulary::default();
        let (mut a, mut b) = (Vec::new(), Vec::new());
        for w in [&b"x1"[..], b"yy", b"x1"] {
            v.count(&mut a, w);
        }
        for w in [&b"yy"[..], b"zz"] {
            v.count(&mut b, w);
        }
        assert_eq!(a, [TermCount { word: 0, count: 2 }, TermCount { word: 1, count: 1 }]);
        assert_eq!(b, [TermCount { word: 1, count: 1 }, TermCount { word: 2, count: 1 }]);
        assert_eq!(v.words(), [&b"x1"[..], b"yy", b"zz"]);
        let mut c = Changes::new(3);
        c.compare(&a, &a);
        assert_eq!(c.total(), 0);
        c.compare(&a, &b);
        assert_eq!(c.total(), 2);
        c.compare(&[], &b);
        assert_eq!(c.total(), 3);
    }
}
