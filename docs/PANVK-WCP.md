# PanVK WCP package format

PanVK is installed as a private Winlator AdrenoTools driver. It is not copied over
Android's vendor Vulkan HAL and does not replace `/vendor/lib64/hw/vulkan.mali.so`.

## Archive

The outer WCP is an XZ- or Zstandard-compressed tar archive. It contains:

- `profile.json`
- `driver/panvk-adrenotools.zip`

The inner ZIP is a regular AdrenoTools driver archive. Its root (or its one
top-level directory) contains `meta.json` and the driver library named by
`libraryName`.

## Profile

```json
{
  "type": "PanVK",
  "versionName": "1.0.0-redmi14c",
  "versionCode": 1,
  "description": "PanVK for Redmi 14C Mali-G52 MC2",
  "driverId": "PanVK-G52-MT6769-Redmi14C",
  "driverArchive": "driver/panvk-adrenotools.zip",
  "files": []
}
```

`driverId` must exactly match the inner AdrenoTools `meta.json` `name`.
The driver archive is extracted only by the existing AdrenoTools importer,
which enforces ZIP path containment, entry count and unpacked-size limits,
validates metadata and verifies that the declared library is inside the package.

## Lifecycle

- Import: Contents Manager validates the profile and payload path, then stores
  the WCP under `files/contents/PanVK/<version>-<code>`.
- Apply: the validated ZIP is installed into the private
  `files/contents/adrenotools/<driverId>` directory.
- Selection: the existing AdrenoTools graphics/renderer selectors enumerate it.
- Remove: removing the PanVK content also removes its AdrenoTools package and
  resets containers/shortcuts that selected that driver through the existing
  AdrenoTools removal path.

The WCP is not considered successfully installed unless the inner driver ZIP
passes the AdrenoTools importer and the installed library is present. The outer
archive must not contain imagefs targets; `files` must be empty.
