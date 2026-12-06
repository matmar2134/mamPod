# SignPath artifact configurations

In the SignPath project, create two artifact configurations and paste in the XML from these files.

| Slug | XML | Files signed |
| --- | --- | --- |
| `app` | [app.xml](artifact-configurations/app.xml) | `mamPod.exe` and the project's built `libgpod*.dll` |
| `msi` | [msi.xml](artifact-configurations/msi.xml) | The generated Windows installer |

The GitHub Actions uploads put the files at the root of each ZIP. Configure the release signing policy to require manual approval for both requests. The workflow submits the installer after the signed app files have been packaged into it.
