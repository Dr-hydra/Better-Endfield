"""Release transport tests use synthetic files and fake HTTP only."""
import contextlib
import copy
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

SCRIPT = Path(__file__).resolve().parents[1]/'PublishRelease.py'
spec = importlib.util.spec_from_file_location('publish_release_under_test', SCRIPT)
publisher = importlib.util.module_from_spec(spec)
spec.loader.exec_module(publisher)
notes_spec = importlib.util.spec_from_file_location('release_notes', SCRIPT.parent/'ci'/'release_notes.py')
notes = importlib.util.module_from_spec(notes_spec)
notes_spec.loader.exec_module(notes)
plugin_spec = importlib.util.spec_from_file_location('dsh_plugin', SCRIPT.parent/'BuildDshPlugin.py')
plugin = importlib.util.module_from_spec(plugin_spec)
plugin_spec.loader.exec_module(plugin)


class ReleaseNotesTests(unittest.TestCase):
    def test_version_boundaries(self):
        changelog = ('# Changes\n## 4.4.7-pre.1 Preview\n预览\n## 4.4.7 Stable\n'
                     '### Windows\n正式\n~~~md\n## 4.4.7 Sample\n~~~\n'
                     '## 4.4.70\nOther\n## 4.4.6（修复）\nEarlier')
        self.assertEqual(notes.release_notes(changelog, 'v4.4.7'),
                         '### Windows\n正式\n~~~md\n## 4.4.7 Sample\n~~~\n')
        self.assertEqual(notes.release_notes(changelog, '4.4.7-pre.1'), '预览\n')
        self.assertEqual(notes.release_notes(changelog, '4.4.6'), 'Earlier\n')

    def test_missing_duplicate_or_empty_release(self):
        for changelog in ('## 4.4.7-pre.1\npreview', '## 4.4.7\nA\n## 4.4.7\nB', '## 4.4.7\n\n## 4.4.6\nC'):
            with self.subTest(changelog=changelog), self.assertRaises(ValueError):
                notes.release_notes(changelog, '4.4.7')


class PluginPackagingTests(unittest.TestCase):
    def test_missing_links_instead_of_arbitrary_reference_count(self):
        guide = '[guide](references/guide.md#usage)'
        root = 'package/skills/bem-creator/references/'
        plugin.verify_references(guide,[root+'guide.md'])
        with self.assertRaisesRegex(SystemExit,'guide.md'):
            plugin.verify_references(guide,[root+str(i)+'.md' for i in range(10)])

    def test_code_only_mode_reaches_staging_and_verification(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            archive = root/'dsh-bem-creator-1.0.0.tgz'
            archive.write_bytes(b'fixture')
            output = root/'output'
            for with_cli in (True,False):
                argv=['BuildDshPlugin.py','--output',str(output)] + ([] if with_cli else ['--no-cli'])
                with patch.object(sys,'argv',argv),contextlib.redirect_stdout(io.StringIO()), \
                        patch.object(plugin,'tool_version',return_value='1.0.0'), \
                        patch.object(plugin,'plugin_manifest',return_value={'version':'1.0.0'}), \
                        patch.object(plugin,'stage') as stage,patch.object(plugin,'smoke',return_value=[]), \
                        patch.object(plugin,'pack',return_value=archive), \
                        patch.object(plugin,'verify',return_value=(10,1)) as verify:
                    plugin.main()
                    self.assertIs(stage.call_args.kwargs['with_cli'],with_cli)
                    verify.assert_called_once_with(archive,'1.0.0',with_cli=with_cli)
            self.assertEqual({p.name for p in output.iterdir()},
                             {archive.name,archive.stem+'.code-only.tgz'})


class Response(io.BytesIO):
    def __init__(self, value, status=200):
        super().__init__(json.dumps(value).encode() if value is not None else b'')
        self.status = status


class FakeGitHub:
    def __init__(self, size, draft=True, wrong_uploaded_size=False):
        self.release = dict(id=1, tag_name='v4.0.3', draft=draft,
                            url='https://api.github.com/repos/test/project/releases/1',
                            upload_url='https://uploads.github.com/repos/test/project/releases/1/assets{?name}',
                            html_url='https://github.com/test/project/releases/tag/v4.0.3',
                            assets=[dict(name='fixture.bin', size=size, state='uploaded', digest='sha256:fixture',
                                         url='https://api.github.com/repos/test/project/releases/assets/2')])
        self.methods = []
        self.urls = []
        self.connections = 0
        self.uploaded = bytearray()
        self.wrong_uploaded_size = wrong_uploaded_size
        self.published = False
        self.after_upload = {}

    def urlopen(self, request, timeout):
        method = request.get_method()
        self.methods.append(method)
        self.urls.append(request.full_url)
        if method == 'GET' and self.connections:
            self.release.update(self.after_upload)
        if method == 'DELETE':
            self.release['assets'] = []
            return Response(None, 204)
        if method == 'PATCH':
            body = json.loads(request.data)
            if body.get('draft') is False:
                self.published = True
            self.release.update(body)
        return Response(copy.deepcopy(self.release))

    def connection(self, host, timeout):
        assert host == 'uploads.github.com'
        self.connections += 1
        outer = self

        class Connection:
            def putrequest(self, method, path):
                assert method == 'POST' and '?name=' in path
                self.name = path.split('?name=')[1]
                self.start = len(outer.uploaded)
            def putheader(self, key, value):
                pass
            def endheaders(self):
                pass
            def send(self, chunk):
                outer.uploaded.extend(chunk)
            def getresponse(self):
                size = len(outer.uploaded)-self.start+(1 if outer.wrong_uploaded_size else 0)
                asset = dict(name=self.name, size=size, state='uploaded', digest='sha256:fixture',
                             browser_download_url='https://example.invalid/'+self.name)
                outer.release['assets'].append(asset)
                return Response(asset, 201)
            def close(self):
                pass

        return Connection()


class PublishReleaseTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        root = Path(self.directory.name)
        self.asset = root/'fixture.bin'
        self.asset.write_bytes(b'new synthetic payload')
        self.notes = root/'notes.md'
        self.notes.write_text('Synthetic release only.\n', encoding='utf-8')
        self.argv = ['PublishRelease.py', '--repo', 'test/project', '--tag', 'v4.0.3',
                     '--target', 'main', '--name', 'Fixture', '--notes-file', str(self.notes),
                     '--asset', 'fixture.bin', str(self.asset)]

    def run_publisher(self, github, extra=(), digest=None, index_update=None):
        digest = digest or Mock(side_effect=AssertionError('Default publication must not hash files'))
        output = io.StringIO()
        with patch.object(publisher, 'credentials', return_value='synthetic-not-a-credential'), \
                patch.object(publisher.subprocess, 'run', side_effect=index_update or AssertionError('No credential process allowed')), \
                patch.object(publisher.urllib.request, 'urlopen', github.urlopen), \
                patch.object(publisher.http.client, 'HTTPSConnection', github.connection), \
                patch.object(publisher.hashlib, 'file_digest', digest), \
                patch.object(sys, 'argv', self.argv+list(extra)), \
                contextlib.redirect_stdout(output):
            publisher.main()
        return output.getvalue(), digest

    def test_default_reuploads_same_size_draft_without_hashing(self):
        github = FakeGitHub(self.asset.stat().st_size)
        output, digest = self.run_publisher(github)
        digest.assert_not_called()
        self.assertIn('DELETE', github.methods)
        self.assertEqual(github.connections, 1)
        self.assertEqual(github.uploaded, self.asset.read_bytes())
        self.assertNotIn('Verified existing', output)
        self.assertNotIn('"digest"', output)
        self.assertFalse(github.published)

    def test_explicit_digest_reuses_uploaded_matching_asset(self):
        github = FakeGitHub(self.asset.stat().st_size)
        digest = Mock(return_value=Mock(hexdigest=Mock(return_value='fixture')))
        output, digest = self.run_publisher(github, ['--verify-digest'], digest)
        digest.assert_called_once()
        self.assertNotIn('DELETE', github.methods)
        self.assertEqual(github.connections, 0)
        self.assertIn('Verified existing draft asset', output)

    def test_previews_never_publish_to_latest_or_refresh_the_index(self):
        self.argv[self.argv.index('--repo')+1] = 'Dr-hydra/Better-Endfield'
        for tag, draft_preview, flags in [('4.4.7-pre.1', False, []), ('v4.4.7-rc.2', False, []),
                                          ('v4.4.7', True, []), ('v4.4.7', False, ['--prerelease'])]:
            with self.subTest(tag=tag, draft_preview=draft_preview, flags=flags):
                github = FakeGitHub(self.asset.stat().st_size)
                github.release.update(tag_name=tag, prerelease=draft_preview)
                self.argv[self.argv.index('--tag')+1] = tag
                output, _ = self.run_publisher(github, ['--publish', '--prune-resources', *flags])
                self.assertIn('omits the standalone BEM Tools',output)
                self.assertTrue(github.published)
                self.assertTrue(github.release['prerelease'])
                self.assertEqual(github.release['make_latest'], 'false')
                self.assertFalse(any('game-resources' in url for url in github.urls))

    def test_project_stable_release_requires_creator_assets(self):
        self.argv[self.argv.index('--repo')+1] = 'Dr-hydra/Better-Endfield'
        github = FakeGitHub(self.asset.stat().st_size)
        with self.assertRaisesRegex(ValueError, 'Missing creator release asset'):
            self.run_publisher(github, ['--publish'])
        self.assertEqual(github.methods, ['GET'])
        self.assertFalse(github.published)

    def test_stable_project_publishes_before_refreshing_the_index(self):
        self.argv[self.argv.index('--repo')+1] = 'Dr-hydra/Better-Endfield'
        self.argv.extend(['--asset', 'BEM-Tools-1.0.0-fixture.zip', str(self.asset)])
        github = FakeGitHub(self.asset.stat().st_size)
        def refresh(command, check):
            self.assertTrue(check and github.published)
            self.assertEqual(Path(command[1]).name,'PublishResourceRelease.py')
            self.assertIn('--refresh-software',command)
            self.assertNotIn('--prune-assets',command)
            software = json.loads(Path(command[command.index('--software-index')+1]).read_bytes())
            self.assertEqual(software['version'],'4.0.3')
            self.assertEqual({entry['name'] for entry in software['assets']},
                             {'fixture.bin','BEM-Tools-1.0.0-fixture.zip'})
        update = Mock(side_effect=refresh)
        self.run_publisher(github, ['--publish'], index_update=update)
        update.assert_called_once()
        self.assertEqual(github.release['make_latest'],'true')

    def test_numeric_release_remains_stable(self):
        github = FakeGitHub(self.asset.stat().st_size)
        self.run_publisher(github, ['--publish'])
        self.assertTrue(github.published)
        self.assertFalse(github.release['prerelease'])
        self.assertEqual(github.release['make_latest'], 'true')

    def test_draft_changes_during_upload_do_not_promote_another_channel(self):
        for edit in (dict(prerelease=True), dict(tag_name='v4.0.3-pre.1'), dict(draft=False)):
            with self.subTest(edit=edit):
                github = FakeGitHub(self.asset.stat().st_size)
                github.after_upload = edit
                with self.assertRaisesRegex(RuntimeError, 'changed during upload'):
                    self.run_publisher(github, ['--publish'])
                self.assertFalse(github.published)
                self.assertNotIn('make_latest', github.release)
                self.assertEqual(github.methods[-1], 'GET')

    def test_default_size_mismatch_stops_before_publication(self):
        github = FakeGitHub(self.asset.stat().st_size, wrong_uploaded_size=True)
        with self.assertRaisesRegex(RuntimeError, 'Uploaded asset verification failed'):
            self.run_publisher(github, ['--publish'])
        self.assertFalse(github.published)

    def test_published_release_remains_protected(self):
        github = FakeGitHub(self.asset.stat().st_size, draft=False)
        with self.assertRaisesRegex(RuntimeError, 'already published release'):
            self.run_publisher(github)
        self.assertEqual(github.methods, ['GET'])
        self.assertEqual(github.connections, 0)


if __name__ == '__main__':
    unittest.main()
