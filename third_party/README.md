# Vendored code

## Clipper2

- Source: https://github.com/AngusJohnson/Clipper2
- Tag `Clipper2_2.0.1`, commit `21ebba05db8894f0c7217ad35ea518080f324946`
- Licence: Boost Software License 1.0 (`clipper2/LICENSE`)

`clipper2/` holds `LICENSE` and `CPP/Clipper2Lib/include/` and `CPP/Clipper2Lib/src/` from that commit, unmodified;
the rest of the upstream repository is left out. The build compiles `clipper.engine.cpp` and `clipper.offset.cpp`.
Nothing is fetched at build time.

To check the files against upstream, compare their git blob hashes with the commit's:

```sh
git clone https://github.com/AngusJohnson/Clipper2 /tmp/clipper2
git -C /tmp/clipper2 ls-tree -r 21ebba05db8894f0c7217ad35ea518080f324946 LICENSE CPP/Clipper2Lib/include CPP/Clipper2Lib/src
git hash-object third_party/clipper2/LICENSE third_party/clipper2/CPP/Clipper2Lib/src/* \
  third_party/clipper2/CPP/Clipper2Lib/include/clipper2/*
```

To move to another Clipper2 version, replace those files with the new commit's, update the tag and commit in
`CMakeLists.txt`, `NOTICE` and this file, and run the tests: the golden bytes show whether the output changed.
