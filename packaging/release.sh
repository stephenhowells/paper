#!/bin/bash
# Builds the package for a release tag and the signed pacman repository it
# goes in. Run as root in an archlinux container (the release workflow does):
#   SIGNING_KEY=<armored private key> packaging/release.sh v1.2.3 <out dir>
# It writes the package and its signature, the repository database and
# files lists with theirs, and the public key, all into <out dir>.
set -euo pipefail

tag=$1
out=$(realpath -m "$2")
here=$(cd "$(dirname "$0")" && pwd)
repo=paper-reader

pkgver=$(sed -n 's/^pkgver=//p' "$here/aur/PKGBUILD")
if [[ $tag != "v$pkgver" ]]; then
    echo "The tag $tag doesn't match pkgver $pkgver in packaging/aur/PKGBUILD." >&2
    exit 1
fi

pacman -Syu --noconfirm --needed base-devel git sudo >/dev/null
sed -i 's/^#en_US.UTF-8/en_US.UTF-8/' /etc/locale.gen
locale-gen >/dev/null

# makepkg won't run as root.
id builder >/dev/null 2>&1 || useradd -m builder
echo 'builder ALL=(ALL) NOPASSWD: ALL' > /etc/sudoers.d/builder
build=$(mktemp -d)
cp "$here/aur/PKGBUILD" "$build/"
chown -R builder "$build"
(cd "$build" && sudo -u builder env LANG=en_US.UTF-8 PKGDEST="$build/out" makepkg -s --noconfirm)

# The key lives only in this process's keyring, removed on exit.
export GNUPGHOME
GNUPGHOME=$(mktemp -d)
trap 'rm -rf "$GNUPGHOME"' EXIT
printf '%s\n' "$SIGNING_KEY" | gpg --batch --quiet --import
fingerprint=$(gpg --batch --with-colons --list-secret-keys | awk -F: '/^fpr:/ {print $10; exit}')

mkdir -p "$out"
package=$(cd "$build/out" && ls "$repo-$pkgver"-*-x86_64.pkg.tar.zst)
cp "$build/out/$package" "$out/"
gpg --batch --yes --local-user "$fingerprint" --detach-sign --no-armor "$out/$package"

# A database holding only this release: pacman wants the newest, and the
# older packages stay on their own releases.
(cd "$out" && GPGKEY=$fingerprint repo-add --sign --key "$fingerprint" "$repo.db.tar.gz" "$package")
# GitHub release assets can't be symlinks, so the names pacman asks for are
# copies.
for name in db files; do
    rm -f "$out/$repo.$name" "$out/$repo.$name.sig"
    cp "$out/$repo.$name.tar.gz" "$out/$repo.$name"
    cp "$out/$repo.$name.tar.gz.sig" "$out/$repo.$name.sig"
done
gpg --batch --armor --export "$fingerprint" > "$out/$repo.asc"
echo "$fingerprint" > "$out/$repo.fingerprint"
echo "Signed $package and the $repo repository with $fingerprint."
